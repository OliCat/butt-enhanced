import React, { useState, useEffect, useRef } from 'react'
import {
    Radio,
    Mic,
    Activity,
    Settings,
    Power,
    Server,
    Volume2,
    ShieldCheck,
    Share2,
    RefreshCw,
    Clock,
    Users,
    HardDrive,
    Sliders,
    Layers,
    AlertCircle,
    CheckCircle2,
    Cpu
} from 'lucide-react'

function formatTime(totalSeconds) {
    if (!totalSeconds || isNaN(totalSeconds) || totalSeconds < 0) return '00:00:00'
    const sec = Math.floor(totalSeconds)
    const hours = Math.floor(sec / 3600)
    const minutes = Math.floor((sec % 3600) / 60)
    const seconds = sec % 60
    return `${hours.toString().padStart(2, '0')}:${minutes
        .toString()
        .padStart(2, '0')}:${seconds.toString().padStart(2, '0')}`
}

function formatBytes(kbytes) {
    if (!kbytes || isNaN(kbytes) || kbytes <= 0) return '0.0 MB'
    const mbytes = kbytes / 1024
    if (mbytes >= 1000) {
        return `${(mbytes / 1024).toFixed(2)} GB`
    }
    return `${mbytes.toFixed(1)} MB`
}

function dbToPercent(db) {
    if (db === undefined || db === null || isNaN(db) || db <= -60) return 0
    if (db >= 0) return 100
    // Linear interpolation from -60 dB (0%) to 0 dB (100%)
    return Math.max(0, Math.min(100, ((db + 60) / 60) * 100))
}

function App() {
    const [status, setStatus] = useState(null)
    const [connectedWs, setConnectedWs] = useState(false)
    const [error, setError] = useState(null)
    const [actionLoading, setActionLoading] = useState(false)
    const [nowTime, setNowTime] = useState(new Date().toLocaleTimeString())
    const [aes67Ip, setAes67Ip] = useState('')
    const [aes67Port, setAes67Port] = useState('')
    const [aes67Dirty, setAes67Dirty] = useState(false)
    const [sdpCopied, setSdpCopied] = useState(false)
    // null = accès accordé ; 'required' = code à saisir ; 'wrong' = code refusé
    const [authState, setAuthState] = useState(null)
    const [codeInput, setCodeInput] = useState('')
    const [authAttempt, setAuthAttempt] = useState(0)

    const wsRef = useRef(null)
    const reconnectTimer = useRef(null)

    useEffect(() => {
        if (!aes67Dirty && status?.aes67) {
            setAes67Ip(status.aes67.destination_ip || '239.69.145.58')
            setAes67Port(String(status.aes67.destination_port || 5004))
        }
    }, [status?.aes67?.destination_ip, status?.aes67?.destination_port, aes67Dirty])

    const getAuthToken = () => {
        const params = new URLSearchParams(window.location.search)
        const urlToken = params.get('token')
        if (urlToken) {
            try {
                localStorage.setItem('butt_auth_token', urlToken)
                // Ne pas laisser le code dans la barre d'adresse et l'historique
                window.history.replaceState(null, '', window.location.pathname)
            } catch (_) {}
            return urlToken
        }
        try {
            return localStorage.getItem('butt_auth_token') || ''
        } catch (_) {
            return ''
        }
    }

    const getAuthHeaders = (extra = {}) => {
        const token = getAuthToken()
        return token ? { ...extra, Authorization: `Bearer ${token}` } : extra
    }

    // Clock update
    useEffect(() => {
        const interval = setInterval(() => {
            setNowTime(new Date().toLocaleTimeString())
        }, 1000)
        return () => clearInterval(interval)
    }, [])

    // Initial hydration & WebSocket connection lifecycle
    useEffect(() => {
        let isMounted = true

        // Vérifie l'accès et récupère l'état, puis ouvre le WebSocket : un
        // WebSocket refusé n'indique jamais au navigateur pourquoi.
        const connect = () => {
            const hadCode = getAuthToken() !== ''
            fetch('/api/status', { headers: getAuthHeaders() })
                .then(async (res) => {
                    if (!isMounted) return
                    if (res.status === 401) {
                        setConnectedWs(false)
                        setAuthState(hadCode ? 'wrong' : 'required')
                        return
                    }
                    if (res.status === 403) {
                        setError("Adresse non autorisée : utilisez l'IP du Mac ou son nom en .local")
                        return
                    }
                    if (!res.ok) throw new Error(`HTTP ${res.status}`)
                    const data = await res.json()
                    if (!isMounted) return
                    setAuthState(null)
                    setStatus(data)
                    connectWebSocket()
                })
                .catch(() => {
                    if (isMounted) reconnectTimer.current = setTimeout(connect, 2000)
                })
        }

        const connectWebSocket = () => {
            const protocol = window.location.protocol === 'https:' ? 'wss:' : 'ws:'
            const host = window.location.host
            const token = getAuthToken()
            const tokenQuery = token ? `?token=${encodeURIComponent(token)}` : ''
            const wsUrl = `${protocol}//${host}/ws${tokenQuery}`

            console.log('Connecting to WebSocket:', wsUrl)
            const ws = new WebSocket(wsUrl)
            wsRef.current = ws

            ws.onopen = () => {
                if (!isMounted) return
                console.log('WebSocket connected')
                setConnectedWs(true)
                setError(null)
            }

            ws.onmessage = (event) => {
                if (!isMounted) return
                try {
                    const data = JSON.parse(event.data)
                    setStatus(data)
                } catch (err) {
                    console.error('WS parse error:', err)
                }
            }

            ws.onerror = () => {
                if (!isMounted) return
                setConnectedWs(false)
            }

            ws.onclose = () => {
                if (!isMounted) return
                console.log('WebSocket closed, attempting reconnect in 2s...')
                setConnectedWs(false)
                reconnectTimer.current = setTimeout(connect, 2000)
            }
        }

        connect()

        return () => {
            isMounted = false
            if (reconnectTimer.current) clearTimeout(reconnectTimer.current)
            if (wsRef.current) wsRef.current.close()
        }
    }, [authAttempt])

    const submitCode = (event) => {
        event.preventDefault()
        try {
            localStorage.setItem('butt_auth_token', codeInput.trim())
        } catch (_) {}
        setCodeInput('')
        setAuthAttempt((n) => n + 1)
    }

    // Send control command
    const sendCommand = async (command, params = {}) => {
        setActionLoading(true)
        try {
            const body = new URLSearchParams({ command, ...params })
            const res = await fetch('/api/control', {
                method: 'POST',
                headers: getAuthHeaders({
                    'Content-Type': 'application/x-www-form-urlencoded'
                }),
                body: body.toString()
            })
            if (res.status === 401) {
                setAuthState('wrong')
                return
            }
            const data = await res.json()
            if (data.status !== 'ok') {
                setError(`Commande ${command} rejetée`)
            } else {
                setError(null)
            }
        } catch (err) {
            console.error('API call failed:', err)
            setError(`Erreur API: ${err.message}`)
        } finally {
            setActionLoading(false)
        }
    }

    const isStreaming = status?.connected // « streaming » reste vrai pendant une reconnexion
    const isRecording = status?.recording
    const sourceMissing = status?.audio?.source_missing
    const isReconnecting = !isStreaming && status?.stream_health?.reconnecting
    const streamWaiting = !isStreaming && status?.audio?.stream_waiting
    const recordWaiting = !isRecording && status?.audio?.record_waiting
    const streamPending = isReconnecting || streamWaiting
    const aesErrorRecent = (status?.aes67?.last_send_error_age_s ?? Infinity) < 60

    if (authState) {
        return (
            <main className="login-layout">
                <form className="login-card" onSubmit={submitCode}>
                    <h1 className="station-title">Radio Cause Commune</h1>
                    <label htmlFor="access-code">Code d’accès à la régie</label>
                    <input
                        id="access-code"
                        type="password"
                        autoComplete="current-password"
                        autoFocus
                        value={codeInput}
                        onChange={(e) => setCodeInput(e.target.value)}
                        aria-describedby="access-help"
                    />
                    {authState === 'wrong' && (
                        <p className="login-error" role="alert">Ce code n’est pas valide.</p>
                    )}
                    <p id="access-help" className="login-help">
                        Il se trouve sur le Mac de régie, dans le fichier <code>~/.butt_web_token</code>.
                    </p>
                    <button className="login-submit" type="submit" disabled={!codeInput.trim()}>
                        Se connecter
                    </button>
                </form>
            </main>
        )
    }

    return (
        <div className="dashboard-layout">
            {/* Top Broadcast Header */}
            <header className="header-container">
                <div className="station-brand">
                    <div className="logo-icon-wrapper">
                        <Radio size={26} color="#ffffff" />
                    </div>
                    <div>
                        <h1 className="station-title">Radio Cause Commune</h1>
                        <p className="station-subtitle">
                            <span>Studio Master • Antenne & Régie IP</span>
                            <span style={{ opacity: 0.5 }}>|</span>
                            <span>BUTT Enhanced Studio Engine</span>
                        </p>
                    </div>
                </div>

                <div className="header-status-group">
                    {error && (
                        <div className="badge badge-live" style={{ background: 'rgba(239, 68, 68, 0.2)' }}>
                            <AlertCircle size={14} /> {error}
                        </div>
                    )}

                    <div className={`badge ${connectedWs ? 'badge-success' : 'badge-live'}`}>
                        <span className={`pulse-dot ${connectedWs ? 'pulse-dot-green' : 'pulse-dot-red'}`} />
                        {connectedWs ? 'SYNC 20Hz' : 'DECONNECTE'}
                    </div>

                    <div className="clock-display">
                        <Clock size={15} style={{ display: 'inline', marginRight: 6, verticalAlign: 'middle' }} />
                        {nowTime}
                    </div>

                    <button
                        className="btn btn-emergency"
                        onClick={() => {
                            if (window.confirm('Confirmer l’ARRÊT D’URGENCE (Coupe diffusion et enregistrement) ?')) {
                                sendCommand('emergency_stop')
                            }
                        }}
                    >
                        <Power size={18} />
                        Arrêt Urgence
                    </button>
                </div>
            </header>

            {/* Source audio absente : BUTT n'ouvre jamais une autre entrée à la place */}
            {sourceMissing && (
                <div className="silence-alert-banner" role="alert">
                    <div>
                        <h3 className="silence-alert-title">
                            <AlertCircle size={22} color="#ffffff" />
                            Source absente : {status?.audio?.device_name}
                        </h3>
                        <p className="silence-alert-subtitle">
                            BUTT la cherche toutes les 3 secondes.{' '}
                            {streamWaiting && recordWaiting
                                ? "La diffusion et l'enregistrement reprendront dès son retour."
                                : streamWaiting
                                ? 'La diffusion reprendra dès son retour.'
                                : recordWaiting
                                ? "L'enregistrement reprendra dès son retour."
                                : 'Vérifiez son câble USB et son alimentation.'}
                        </p>
                    </div>
                </div>
            )}

            {/* Détecteur de Silence Visuel — Bandeau d'Alerte Rouge (Étape 2) */}
            {status?.silence?.alarm && (
                <div className="silence-alert-banner" role="alert">
                    <div>
                        <h3 className="silence-alert-title">
                            <AlertCircle size={22} color="#ffffff" />
                            ALERTE BLANC ANTENNE — SILENCE DÉTECTÉ DEPUIS {(status?.silence?.duration_seconds ?? 0).toFixed(1)}s
                        </h3>
                        <p className="silence-alert-subtitle">
                            Le signal audio d'entrée est sous le seuil configuré ({status?.silence?.threshold_db ?? -50} dB) au-delà du délai d'alerte ({status?.silence?.alert_delay_seconds ?? 10}s). Vérifiez la console AEQ Capitol IP.
                        </p>
                    </div>
                    <div className="badge badge-live" style={{ background: '#ffffff', color: '#dc2626', fontSize: '0.85rem', padding: '0.45rem 0.9rem' }}>
                        SILENCE {(status?.silence?.duration_seconds ?? 0).toFixed(0)}s
                    </div>
                </div>
            )}

            {/* Master Transport & Timers Ribbon */}
            <div className="ribbon-container">
                {/* On-Air Streaming Ribbon */}
                <div className={`ribbon-card ${isStreaming ? 'live-active' : ''}`}>
                    <div className="ribbon-info">
                        <div style={{ display: 'flex', alignItems: 'center', gap: '0.65rem', flexWrap: 'wrap' }}>
                            <div className={`badge ${isStreaming ? 'badge-live' : streamPending ? 'badge-recording' : 'badge-idle'}`}>
                                <Radio size={14} />
                                {isStreaming
                                    ? 'EN DIRECT (ON AIR)'
                                    : streamWaiting
                                    ? 'EN ATTENTE DE LA SOURCE'
                                    : isReconnecting
                                    ? 'RECONNEXION AUTO...'
                                    : 'VEILLE STREAM'}
                            </div>
                            <span style={{ fontSize: '0.8125rem', color: '#94a3b8' }}>
                                Serveur: <strong style={{ color: '#f8fafc' }}>{status?.server?.name || 'Aucun'}</strong>
                            </span>
                            {status?.stream_health?.reconnect_count > 0 && (
                                <span className="badge badge-recording" style={{ fontSize: '0.68rem' }}>
                                    <RefreshCw size={11} /> {status.stream_health.reconnect_count} reconn.
                                </span>
                            )}
                        </div>
                        <div className="timer-large">{formatTime(status?.stream_seconds)}</div>
                        <div className="meta-row" style={{ flexWrap: 'wrap' }}>
                            <span className="meta-item">
                                <Users size={14} color="#3b82f6" />
                                <strong>{status?.listeners ?? 0}</strong> auditeurs
                            </span>
                            <span className="meta-item">
                                <Activity size={14} color="#10b981" />
                                {formatBytes(status?.kbytes_sent)} émis
                            </span>
                            <span className="meta-item" style={{ color: isStreaming ? '#34d399' : '#94a3b8' }}>
                                Débit: <strong>{isStreaming ? `${(status?.stream_health?.effective_kbps || status?.audio?.bitrate || 0).toFixed(0)} kbps` : '0 kbps'}</strong> / {status?.audio?.bitrate || 192}k ({status?.audio?.codec || 'MP3'})
                            </span>
                        </div>
                    </div>

                    <button
                        className={`btn ${isStreaming || streamPending ? 'btn-danger' : 'btn-primary'}`}
                        style={{ minWidth: 140, height: 48 }}
                        disabled={actionLoading}
                        onClick={() => sendCommand(isStreaming || streamPending ? 'stop_streaming' : 'start_streaming')}
                    >
                        {isStreaming ? (
                            <>
                                <Power size={18} /> COUPER DIRECT
                            </>
                        ) : streamPending ? (
                            <>
                                <Power size={18} /> ANNULER
                            </>
                        ) : (
                            <>
                                <Radio size={18} /> LANCER DIRECT
                            </>
                        )}
                    </button>
                </div>

                {/* Studio Recording Ribbon */}
                <div className={`ribbon-card ${isRecording ? 'rec-active' : ''}`}>
                    <div className="ribbon-info">
                        <div style={{ display: 'flex', alignItems: 'center', gap: '0.65rem' }}>
                            <div className={`badge ${isRecording ? 'badge-recording' : 'badge-idle'}`}>
                                <Mic size={14} />
                                {isRecording ? 'ENREGISTREMENT EN COURS' : recordWaiting ? 'EN ATTENTE DE LA SOURCE' : 'VEILLE ENREGISTREMENT'}
                            </div>
                        </div>
                        <div className="timer-large">{formatTime(status?.rec_seconds)}</div>
                        <div className="meta-row">
                            <span className="meta-item">
                                <HardDrive size={14} color="#f59e0b" />
                                <strong>{formatBytes(status?.kbytes_written)}</strong> sauvegardés
                            </span>
                            <span className="meta-item" style={{ opacity: 0.8 }}>
                                Format: Broadcast WAV / FLAC / MP3
                            </span>
                        </div>
                    </div>

                    <button
                        className={`btn ${isRecording || recordWaiting ? 'btn-danger' : 'btn-success'}`}
                        style={{ minWidth: 140, height: 48 }}
                        disabled={actionLoading}
                        onClick={() => sendCommand(isRecording || recordWaiting ? 'stop_recording' : 'start_recording')}
                    >
                        {isRecording ? (
                            <>
                                <Power size={18} /> STOP REC
                            </>
                        ) : recordWaiting ? (
                            <>
                                <Power size={18} /> ANNULER
                            </>
                        ) : (
                            <>
                                <Mic size={18} /> ENREGISTRER
                            </>
                        )}
                    </button>
                </div>
            </div>

            {/* Core Modules Grid */}
            <div className="grid-2">
                {/* 1. High-Precision Audio Levels (VU-Meters) & Input Device Selector */}
                <section className="card">
                    <div className="card-header">
                        <h2 className="card-title">
                            <Activity size={20} color="#3b82f6" />
                            Niveaux Audio Entrée Régie
                        </h2>
                        {isStreaming ? (
                            <span className="badge badge-live">Verrouillé en direct</span>
                        ) : (
                            <span className="badge badge-blue">
                                {(status?.audio?.samplerate || 48000) / 1000} kHz • Stéréo
                            </span>
                        )}
                    </div>

                    {/* Audio Interface Selector */}
                    <div style={{ marginBottom: '1.25rem' }}>
                        <label className="form-label" style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                            <span>Interface / Carte son d'entrée :</span>
                            <span style={{ fontSize: '0.75rem', color: '#94a3b8' }}>
                                {status?.audio?.devices?.length || 0} périphériques détectés
                            </span>
                        </label>
                        <select
                            className="select-input"
                            value={status?.audio?.selected_index ?? 0}
                            disabled={isStreaming || actionLoading}
                            onChange={(e) => {
                                const newIdx = parseInt(e.target.value, 10)
                                sendCommand('select_audio_device', { index: newIdx })
                            }}
                        >
                            {sourceMissing && (
                                <option value={-1} disabled>
                                    {status?.audio?.device_name} (absente)
                                </option>
                            )}
                            {status?.audio?.devices?.map((dev) => (
                                <option key={dev.index} value={dev.index}>
                                    {dev.name} ({dev.channels} ch)
                                </option>
                            ))}
                        </select>
                    </div>

                    <div className="vu-channel-group">
                        {/* Left Channel */}
                        <div>
                            <div className="vu-channel-header">
                                <span>CANAL GAUCHE (L)</span>
                                <div className="vu-db-readout">
                                    <span>{(status?.vu?.left ?? -90).toFixed(1)} dB</span>
                                    <span style={{ color: '#94a3b8', fontSize: '0.75rem', marginLeft: 8 }}>
                                        Peak: {(status?.vu?.left_peak ?? -90).toFixed(1)} dB
                                    </span>
                                </div>
                            </div>
                            <div className="vu-meter-track">
                                <div
                                    className="vu-meter-bar"
                                    style={{ width: `${dbToPercent(status?.vu?.left)}%` }}
                                />
                                {status?.vu?.left_peak > -60 && (
                                    <div
                                        className="vu-peak-line"
                                        style={{ left: `${dbToPercent(status?.vu?.left_peak)}%` }}
                                    />
                                )}
                            </div>
                        </div>

                        {/* Right Channel */}
                        <div>
                            <div className="vu-channel-header">
                                <span>CANAL DROIT (R)</span>
                                <div className="vu-db-readout">
                                    <span>{(status?.vu?.right ?? -90).toFixed(1)} dB</span>
                                    <span style={{ color: '#94a3b8', fontSize: '0.75rem', marginLeft: 8 }}>
                                        Peak: {(status?.vu?.right_peak ?? -90).toFixed(1)} dB
                                    </span>
                                </div>
                            </div>
                            <div className="vu-meter-track">
                                <div
                                    className="vu-meter-bar"
                                    style={{ width: `${dbToPercent(status?.vu?.right)}%` }}
                                />
                                {status?.vu?.right_peak > -60 && (
                                    <div
                                        className="vu-peak-line"
                                        style={{ left: `${dbToPercent(status?.vu?.right_peak)}%` }}
                                    />
                                )}
                            </div>
                        </div>

                        {/* Scale Ticks */}
                        <div className="vu-scale-ticks">
                            <span>-60</span>
                            <span>-40</span>
                            <span>-24</span>
                            <span>-18</span>
                            <span>-12</span>
                            <span>-6</span>
                            <span>-3</span>
                            <span>0 dB</span>
                        </div>

                        {/* Détecteur de Silence Visuel (Configuration & Statut temps réel) */}
                        <div className="info-box" style={{ marginTop: '0.4rem' }}>
                            <div className="info-row">
                                <span className="info-row-label">Surveillance Blanc Antenne :</span>
                                <span
                                    className={`badge ${
                                        status?.silence?.alarm
                                            ? 'badge-live'
                                            : status?.silence?.detected
                                            ? 'badge-recording'
                                            : 'badge-success'
                                    }`}
                                >
                                    {status?.silence?.alarm
                                        ? `ALERTE SILENCE (${(status?.silence?.duration_seconds ?? 0).toFixed(1)}s)`
                                        : status?.silence?.detected
                                        ? `PRÉ-ALERTE (${(status?.silence?.duration_seconds ?? 0).toFixed(1)}s / ${status?.silence?.alert_delay_seconds ?? 10}s)`
                                        : 'SIGNAL AUDIO OK'}
                                </span>
                            </div>
                            <div style={{ display: 'flex', gap: '0.6rem', marginTop: '0.35rem', alignItems: 'center' }}>
                                <div style={{ flex: 1 }}>
                                    <label className="form-label" style={{ fontSize: '0.72rem', marginBottom: '0.2rem' }}>
                                        Seuil de silence :
                                    </label>
                                    <select
                                        className="select-input"
                                        style={{ padding: '0.4rem 0.6rem', fontSize: '0.8rem' }}
                                        value={Math.round(Math.abs(status?.silence?.threshold_db ?? -50))}
                                        onChange={(e) => {
                                            sendCommand('set_silence_config', {
                                                threshold_db: e.target.value,
                                                alert_delay_seconds: status?.silence?.alert_delay_seconds ?? 10
                                            })
                                        }}
                                    >
                                        <option value={35}>-35 dB (Sensible)</option>
                                        <option value={45}>-45 dB (Standard)</option>
                                        <option value={50}>-50 dB (Studio Régie)</option>
                                        <option value={60}>-60 dB (Bruit de fond)</option>
                                        <option value={70}>-70 dB (Silence numérique)</option>
                                    </select>
                                </div>
                                <div style={{ flex: 1 }}>
                                    <label className="form-label" style={{ fontSize: '0.72rem', marginBottom: '0.2rem' }}>
                                        Délai alerte bandeau rouge :
                                    </label>
                                    <select
                                        className="select-input"
                                        style={{ padding: '0.4rem 0.6rem', fontSize: '0.8rem' }}
                                        value={Math.round(status?.silence?.alert_delay_seconds ?? 10)}
                                        onChange={(e) => {
                                            sendCommand('set_silence_config', {
                                                threshold_db: Math.abs(status?.silence?.threshold_db ?? -50),
                                                alert_delay_seconds: e.target.value
                                            })
                                        }}
                                    >
                                        <option value={3}>3 secondes</option>
                                        <option value={5}>5 secondes</option>
                                        <option value={10}>10 secondes</option>
                                        <option value={15}>15 secondes</option>
                                        <option value={30}>30 secondes</option>
                                    </select>
                                </div>
                            </div>
                        </div>
                    </div>
                </section>

                {/* 2. Server Profiles & Broadcast Route */}
                <section className="card">
                    <div className="card-header">
                        <h2 className="card-title">
                            <Server size={20} color="#8b5cf6" />
                            Serveurs de Diffusion
                        </h2>
                        {isStreaming ? (
                            <span className="badge badge-live">Verrouillé en diffusion</span>
                        ) : (
                            <span className="badge badge-success">Prêt pour switch</span>
                        )}
                    </div>

                    <div style={{ display: 'flex', flexDirection: 'column', gap: '1rem' }}>
                        <div>
                            <label className="form-label">Sélection du profil de diffusion :</label>
                            <select
                                className="select-input"
                                value={status?.server?.selected_index ?? 0}
                                disabled={isStreaming || actionLoading}
                                onChange={(e) => {
                                    const newIdx = parseInt(e.target.value, 10)
                                    sendCommand('select_server', { index: newIdx })
                                }}
                            >
                                {status?.server?.list?.map((srv) => (
                                    <option key={srv.index} value={srv.index}>
                                        {srv.name || `Serveur #${srv.index + 1}`} ({srv.type} - {srv.addr}:{srv.port})
                                    </option>
                                ))}
                            </select>
                        </div>

                        <div className="info-box">
                            <div className="info-row">
                                <span className="info-row-label">Serveur sélectionné :</span>
                                <span className="info-row-value">{status?.server?.name || 'N/A'}</span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Adresse cible & Port :</span>
                                <span className="info-row-value">
                                    {status?.server?.addr}:{status?.server?.port}
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Point de montage (Mount) :</span>
                                <span className="info-row-value">{status?.server?.mount || '/live'}</span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Protocole & Codec :</span>
                                <span className="info-row-value">
                                    {status?.server?.type} • {status?.audio?.codec || 'MP3'}
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Débit effectif / Cible :</span>
                                <span className="info-row-value" style={{ color: isStreaming ? '#34d399' : '#94a3b8' }}>
                                    {isStreaming ? `${(status?.stream_health?.effective_kbps || 0).toFixed(1)} kbps` : '0.0 kbps'} / {status?.stream_health?.target_kbps || status?.audio?.bitrate || 192} kbps
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Reconnexion automatique :</span>
                                <div style={{ display: 'flex', alignItems: 'center', gap: '0.5rem' }}>
                                    <span className="info-row-value" style={{ fontSize: '0.75rem', color: '#94a3b8' }}>
                                        {status?.stream_health?.reconnect_count ?? 0} reconn. (délai {status?.stream_health?.reconnect_delay_sec ?? 1}s)
                                    </span>
                                    <button
                                        className={`toggle-btn ${status?.stream_health?.auto_reconnect ? 'active' : ''}`}
                                        style={{ transform: 'scale(0.85)' }}
                                        onClick={() => sendCommand('toggle_auto_reconnect')}
                                    >
                                        <div className="toggle-thumb" />
                                    </button>
                                </div>
                            </div>
                        </div>
                    </div>
                </section>

                {/* 3. Thimeo StereoTool FM PRO Studio Control */}
                <section className="card">
                    <div className="card-header">
                        <h2 className="card-title">
                            <Sliders size={20} color="#f59e0b" />
                            Traitement Thimeo StereoTool
                        </h2>
                        <div style={{ display: 'flex', gap: '0.5rem', alignItems: 'center' }}>
                            {status?.stereo_tool?.license_valid && (
                                <span className="badge badge-success">
                                    <ShieldCheck size={14} /> LICENCE FM PRO OK
                                </span>
                            )}
                            <span className="badge badge-idle">
                                <Cpu size={14} /> Latence: {status?.stereo_tool?.latency_ms ?? 0} ms
                            </span>
                        </div>
                    </div>

                    <div style={{ display: 'flex', flexDirection: 'column', gap: '1.25rem' }}>
                        {/* Streaming Processor */}
                        <div style={{ borderBottom: '1px solid #1e293b', paddingBottom: '1rem' }}>
                            <div className="switch-group">
                                <span className="switch-label">Traitement Diffusion (Streaming)</span>
                                <button
                                    className={`toggle-btn ${status?.stereo_tool?.stream_enabled ? 'active' : ''}`}
                                    onClick={() => sendCommand('toggle_stereotool', { target: 'stream' })}
                                >
                                    <div className="toggle-thumb" />
                                </button>
                            </div>
                            <div style={{ marginTop: '0.5rem' }}>
                                <label className="form-label">Preset Streaming (.sts) :</label>
                                <select
                                    className="select-input"
                                    value={
                                        status?.stereo_tool?.stream_preset
                                            ? status.stereo_tool.stream_preset.split('/').pop()
                                            : ''
                                    }
                                    onChange={(e) => {
                                        sendCommand('load_stereotool_preset', {
                                            target: 'stream',
                                            preset: e.target.value
                                        })
                                    }}
                                >
                                    <option value="">-- Sélectionner un preset --</option>
                                    {status?.stereo_tool?.available_presets?.map((p) => (
                                        <option key={p.path || p.name} value={p.name}>
                                            {p.name}
                                        </option>
                                    ))}
                                </select>
                            </div>
                        </div>

                        {/* Recording Processor */}
                        <div>
                            <div className="switch-group">
                                <span className="switch-label">Traitement Enregistrement (Recording)</span>
                                <button
                                    className={`toggle-btn ${status?.stereo_tool?.rec_enabled ? 'active' : ''}`}
                                    onClick={() => sendCommand('toggle_stereotool', { target: 'rec' })}
                                >
                                    <div className="toggle-thumb" />
                                </button>
                            </div>
                            <div style={{ marginTop: '0.5rem' }}>
                                <label className="form-label">Preset Enregistrement (.sts) :</label>
                                <select
                                    className="select-input"
                                    value={
                                        status?.stereo_tool?.rec_preset
                                            ? status.stereo_tool.rec_preset.split('/').pop()
                                            : ''
                                    }
                                    onChange={(e) => {
                                        sendCommand('load_stereotool_preset', {
                                            target: 'rec',
                                            preset: e.target.value
                                        })
                                    }}
                                >
                                    <option value="">-- Sélectionner un preset --</option>
                                    {status?.stereo_tool?.available_presets?.map((p) => (
                                        <option key={p.path || p.name} value={p.name}>
                                            {p.name}
                                        </option>
                                    ))}
                                </select>
                            </div>
                        </div>
                    </div>
                </section>

                {/* 4. AES67 Unicast / Multicast Output (OBS Studio Link) */}
                <section className="card">
                    <div className="card-header">
                        <h2 className="card-title">
                            <Share2 size={20} color="#10b981" />
                            Passerelle Sortie AES67 (OBS Link)
                        </h2>
                        <div style={{ display: 'flex', gap: '0.5rem', alignItems: 'center' }}>
                            <span className={`badge ${status?.aes67?.multicast ? 'badge-blue' : 'badge-success'}`}>
                                {status?.aes67?.multicast ? 'MODE MULTICAST' : 'MODE UNICAST (SÛR)'}
                            </span>
                            <div className={`badge ${status?.aes67?.active ? 'badge-success' : 'badge-idle'}`}>
                                {status?.aes67?.active ? 'ACTIF' : 'DÉSACTIVÉ'}
                            </div>
                        </div>
                    </div>

                    <div style={{ display: 'flex', flexDirection: 'column', gap: '1rem' }}>
                        <div className="switch-group">
                            <span className="switch-label">Émission continue du flux RTP/AES67 vers OBS</span>
                            <button
                                className={`toggle-btn ${status?.aes67?.active ? 'active' : ''}`}
                                onClick={() => sendCommand('toggle_aes67')}
                            >
                                <div className="toggle-thumb" />
                            </button>
                        </div>

                        {/* Configuration IP Cible (Unicast OBS ou Multicast) + Port */}
                        <div>
                            <label className="form-label">
                                Adresse IPv4 Cible (IP locale PC OBS pour Unicast, ou 239.x.x.x) & Port :
                            </label>
                            <div style={{ display: 'flex', gap: '0.5rem' }}>
                                <input
                                    type="text"
                                    className="select-input"
                                    style={{ flex: 2 }}
                                    placeholder="ex: 192.168.1.50 (Unicast OBS)"
                                    value={aes67Ip}
                                    onChange={(e) => {
                                        setAes67Ip(e.target.value)
                                        setAes67Dirty(true)
                                    }}
                                />
                                <input
                                    type="number"
                                    className="select-input"
                                    style={{ width: '95px' }}
                                    placeholder="5004"
                                    value={aes67Port}
                                    onChange={(e) => {
                                        setAes67Port(e.target.value)
                                        setAes67Dirty(true)
                                    }}
                                />
                                <button
                                    className="btn btn-primary"
                                    style={{ padding: '0 0.9rem' }}
                                    disabled={actionLoading}
                                    onClick={async () => {
                                        await sendCommand('set_aes67_config', {
                                            ip: aes67Ip.trim(),
                                            port: parseInt(aes67Port, 10) || 5004
                                        })
                                        setAes67Dirty(false)
                                    }}
                                >
                                    Appliquer
                                </button>
                            </div>
                        </div>

                        {/* Métriques Réseau AES67 Temps Réel (Étape 2) */}
                        <div className="telemetry-grid">
                            <div className="telemetry-box">
                                <span className="telemetry-label">Cadence RTP</span>
                                <span className="telemetry-value" style={{ color: status?.aes67?.active ? '#34d399' : '#94a3b8' }}>
                                    {status?.aes67?.active ? `${Math.round(status?.aes67?.pps || 0)} pkt/s` : '0 pkt/s'}
                                </span>
                            </div>
                            <div className="telemetry-box">
                                <span className="telemetry-label">Débit Réseau</span>
                                <span className="telemetry-value">
                                    {status?.aes67?.active ? `${((status?.aes67?.bitrate_kbps || 0) / 1000).toFixed(2)} Mbps` : '0.00 Mbps'}
                                </span>
                            </div>
                            <div className="telemetry-box">
                                <span className="telemetry-label">Gigue / Perte</span>
                                <span className="telemetry-value" style={{ color: aesErrorRecent ? '#f87171' : '#e2e8f0' }}>
                                    {(status?.aes67?.jitter_us || 0).toFixed(0)} µs • {status?.aes67?.send_errors || 0} err
                                </span>
                            </div>
                        </div>

                        <div className="info-box">
                            <div className="info-row">
                                <span className="info-row-label">Destination active :</span>
                                <span className="info-row-value">
                                    {status?.aes67?.destination_ip}:{status?.aes67?.destination_port} ({status?.aes67?.multicast ? `Multicast TTL=${status?.aes67?.ttl ?? 1}` : 'Unicast Direct'})
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Format Audio :</span>
                                <span className="info-row-value">
                                    L{status?.aes67?.bit_depth || 24} PCM {((status?.aes67?.sample_rate || 48000) / 1000).toFixed(1)} kHz Stéréo (1 ms anti-burst)
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Paquets émis en direct :</span>
                                <span className="info-row-value">
                                    {status?.aes67?.packets_sent?.toLocaleString() || 0} pkts
                                    {status?.aes67?.last_interval_us > 0 && ` (~${(status.aes67.last_interval_us / 1000).toFixed(2)} ms/pkt)`}
                                </span>
                            </div>
                            {status?.aes67?.last_send_error && (
                                <div className="info-row">
                                    <span className="info-row-label">Dernière erreur d'envoi :</span>
                                    <span className="info-row-value">
                                        il y a {formatTime(status.aes67.last_send_error_age_s)} ({status.aes67.last_send_error})
                                    </span>
                                </div>
                            )}
                            <div className="info-row">
                                <span className="info-row-label">Horloge de la source :</span>
                                <span className="info-row-value">
                                    {(status?.aes67?.clock_ppm ?? 0).toFixed(1)} ppm • marge {(status?.aes67?.buffer_min_ms ?? 0).toFixed(0)} ms
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Trous / sauts :</span>
                                <span className="info-row-value">
                                    {status?.aes67?.rb_underruns ?? 0} / {status?.aes67?.rb_drops ?? 0}
                                </span>
                            </div>
                            {status?.blackhole && (
                                <div className="info-row">
                                    <span className="info-row-label">Sortie BlackHole (Audition) :</span>
                                    <span className="info-row-value">
                                        {status.blackhole.clock_ppm.toFixed(1)} ppm • réserve {status.blackhole.reserve_ms} ms • trous {status.blackhole.underruns}
                                    </span>
                                </div>
                            )}
                            <div className="info-row">
                                <span className="info-row-label">Horloge PTP (IEEE 1588) :</span>
                                <div style={{ display: 'flex', alignItems: 'center', gap: '0.5rem' }}>
                                    <span className="info-row-value" style={{ fontSize: '0.75rem', color: '#94a3b8' }}>
                                        {status?.aes67?.ptp_enabled
                                            ? 'Simulée : aucun effet'
                                            : 'Désactivée'}
                                    </span>
                                    <button
                                        className={`toggle-btn ${status?.aes67?.ptp_enabled ? 'active' : ''}`}
                                        style={{ transform: 'scale(0.85)' }}
                                        onClick={() => sendCommand('toggle_aes67_ptp')}
                                    >
                                        <div className="toggle-thumb" />
                                    </button>
                                </div>
                            </div>
                            <div className="info-row" style={{ alignItems: 'center' }}>
                                <span className="info-row-label">Description Session (OBS / VLC) :</span>
                                <button
                                    className="btn"
                                    style={{ padding: '0.25rem 0.65rem', fontSize: '0.75rem', background: '#1e293b', color: '#e2e8f0' }}
                                    onClick={() => {
                                        if (status?.aes67?.sdp) {
                                            navigator.clipboard.writeText(status.aes67.sdp)
                                            setSdpCopied(true)
                                            setTimeout(() => setSdpCopied(false), 2000)
                                        }
                                    }}
                                >
                                    {sdpCopied ? '✓ SDP Copié !' : 'Copier SDP'}
                                </button>
                            </div>
                        </div>
                    </div>
                </section>
            </div>
        </div>
    )
}

export default App
