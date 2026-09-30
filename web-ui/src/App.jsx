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

    const wsRef = useRef(null)
    const reconnectTimer = useRef(null)

    // Clock update
    useEffect(() => {
        const interval = setInterval(() => {
            setNowTime(new Date().toLocaleTimeString())
        }, 1000)
        return () => clearInterval(interval)
    }, [])

    // WebSocket connection & lifecycle
    useEffect(() => {
        let isMounted = true

        const connectWebSocket = () => {
            const protocol = window.location.protocol === 'https:' ? 'wss:' : 'ws:'
            const host = window.location.host
            const wsUrl = `${protocol}//${host}/ws`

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
                reconnectTimer.current = setTimeout(connectWebSocket, 2000)
            }
        }

        connectWebSocket()

        return () => {
            isMounted = false
            if (reconnectTimer.current) clearTimeout(reconnectTimer.current)
            if (wsRef.current) wsRef.current.close()
        }
    }, [])

    // Send control command
    const sendCommand = async (command, params = {}) => {
        setActionLoading(true)
        try {
            const body = new URLSearchParams({ command, ...params })
            const res = await fetch('/api/control', {
                method: 'POST',
                headers: {
                    'Content-Type': 'application/x-www-form-urlencoded'
                },
                body: body.toString()
            })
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

    const isStreaming = status?.streaming || status?.connected
    const isRecording = status?.recording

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

            {/* Master Transport & Timers Ribbon */}
            <div className="ribbon-container">
                {/* On-Air Streaming Ribbon */}
                <div className={`ribbon-card ${isStreaming ? 'live-active' : ''}`}>
                    <div className="ribbon-info">
                        <div style={{ display: 'flex', alignItems: 'center', gap: '0.65rem' }}>
                            <div className={`badge ${isStreaming ? 'badge-live' : 'badge-idle'}`}>
                                <Radio size={14} />
                                {isStreaming ? 'EN DIRECT (ON AIR)' : 'VEILLE STREAM'}
                            </div>
                            <span style={{ fontSize: '0.8125rem', color: '#94a3b8' }}>
                                Serveur: <strong style={{ color: '#f8fafc' }}>{status?.server?.name || 'Aucun'}</strong>
                            </span>
                        </div>
                        <div className="timer-large">{formatTime(status?.stream_seconds)}</div>
                        <div className="meta-row">
                            <span className="meta-item">
                                <Users size={14} color="#3b82f6" />
                                <strong>{status?.listeners ?? 0}</strong> auditeurs
                            </span>
                            <span className="meta-item">
                                <Activity size={14} color="#10b981" />
                                {formatBytes(status?.kbytes_sent)} émis
                            </span>
                            <span className="meta-item" style={{ opacity: 0.8 }}>
                                {status?.audio?.codec || 'MP3'} {status?.audio?.bitrate || 192}k @ {(status?.audio?.samplerate || 48000) / 1000}kHz
                            </span>
                        </div>
                    </div>

                    <button
                        className={`btn ${isStreaming ? 'btn-danger' : 'btn-primary'}`}
                        style={{ minWidth: 140, height: 48 }}
                        disabled={actionLoading}
                        onClick={() => sendCommand(isStreaming ? 'stop_streaming' : 'start_streaming')}
                    >
                        {isStreaming ? (
                            <>
                                <Power size={18} /> COUPER DIRECT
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
                                {isRecording ? 'ENREGISTREMENT EN COURS' : 'VEILLE ENREGISTREMENT'}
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
                        className={`btn ${isRecording ? 'btn-danger' : 'btn-success'}`}
                        style={{ minWidth: 140, height: 48 }}
                        disabled={actionLoading}
                        onClick={() => sendCommand(isRecording ? 'stop_recording' : 'start_recording')}
                    >
                        {isRecording ? (
                            <>
                                <Power size={18} /> STOP REC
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

                {/* 4. AES67 Multicast Output (OBS Studio Link) */}
                <section className="card">
                    <div className="card-header">
                        <h2 className="card-title">
                            <Share2 size={20} color="#10b981" />
                            Passerelle Sortie AES67 (OBS Link)
                        </h2>
                        <div className={`badge ${status?.aes67?.active ? 'badge-success' : 'badge-idle'}`}>
                            {status?.aes67?.active ? 'MULTICAST ACTIF' : 'DESACTIVE'}
                        </div>
                    </div>

                    <div style={{ display: 'flex', flexDirection: 'column', gap: '1rem' }}>
                        <div className="switch-group">
                            <span className="switch-label">Émission continue du flux AES67 vers OBS</span>
                            <button
                                className={`toggle-btn ${status?.aes67?.active ? 'active' : ''}`}
                                onClick={() => sendCommand('toggle_aes67')}
                            >
                                <div className="toggle-thumb" />
                            </button>
                        </div>

                        <div className="info-box">
                            <div className="info-row">
                                <span className="info-row-label">Destination Multicast :</span>
                                <span className="info-row-value">
                                    {status?.aes67?.destination_ip}:{status?.aes67?.destination_port}
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Format Audio :</span>
                                <span className="info-row-value">
                                    L24 PCM 48.0 kHz Stéréo (1 ms isochrone)
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Paquets émis en direct :</span>
                                <span className="info-row-value">
                                    {status?.aes67?.packets_sent?.toLocaleString() || 0} pkts
                                </span>
                            </div>
                            <div className="info-row">
                                <span className="info-row-label">Synchronisation horloge :</span>
                                <span className="info-row-value">
                                    PTP {status?.aes67?.ptp_enabled ? 'ON' : 'OFF'} • SAP {status?.aes67?.sap_enabled ? 'ON' : 'OFF'}
                                </span>
                            </div>
                        </div>
                    </div>
                </section>
            </div>
        </div>
    )
}

export default App
