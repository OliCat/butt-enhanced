#!/bin/bash
# Script d'installation et de gestion du service launchd macOS pour BUTT Enhanced (Mode Headless)
# Usage: ./scripts/install_macos_service.sh [install|uninstall|status|restart|logs]

set -e

LABEL="fr.causecommune.butt-enhanced"
PLIST_DEST="${HOME}/Library/LaunchAgents/${LABEL}.plist"
LOG_DIR="${HOME}/Library/Logs"
OUT_LOG="${LOG_DIR}/butt-enhanced.log"
ERR_LOG="${LOG_DIR}/butt-enhanced.err.log"
WEB_PORT="${BUTT_WEB_PORT:-8080}"
WEB_BIND="${BUTT_WEB_BIND:-0.0.0.0}"

# Détection automatique du binaire BUTT.app
if [ -x "/Applications/BUTT.app/Contents/MacOS/BUTT" ]; then
    BUTT_BIN="/Applications/BUTT.app/Contents/MacOS/BUTT"
elif [ -x "$(pwd)/build/BUTT.app/Contents/MacOS/BUTT" ]; then
    BUTT_BIN="$(pwd)/build/BUTT.app/Contents/MacOS/BUTT"
else
    SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
    if [ -x "${SCRIPT_DIR}/../../MacOS/BUTT" ]; then
        BUTT_BIN="$(cd "${SCRIPT_DIR}/../../MacOS" && pwd)/BUTT"
    else
        BUTT_BIN="/Applications/BUTT.app/Contents/MacOS/BUTT"
    fi
fi

ACTION="${1:-install}"

case "$ACTION" in
    install)
        mkdir -p "${HOME}/Library/LaunchAgents"
        mkdir -p "${LOG_DIR}"

        cat > "${PLIST_DEST}" << EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>${LABEL}</string>

    <key>ProgramArguments</key>
    <array>
        <string>${BUTT_BIN}</string>
        <string>-H</string>
    </array>

    <key>EnvironmentVariables</key>
    <dict>
        <key>HOME</key>
        <string>${HOME}</string>
        <key>BUTT_WEB_BIND</key>
        <string>${WEB_BIND}</string>
        <key>BUTT_WEB_PORT</key>
        <string>${WEB_PORT}</string>
        <key>PATH</key>
        <string>/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin</string>
    </dict>

    <key>RunAtLoad</key>
    <true/>

    <key>KeepAlive</key>
    <dict>
        <key>SuccessfulExit</key>
        <false/>
    </dict>

    <key>ThrottleInterval</key>
    <integer>5</integer>

    <key>ProcessType</key>
    <string>Interactive</string>

    <key>StandardOutPath</key>
    <string>${OUT_LOG}</string>

    <key>StandardErrorPath</key>
    <string>${ERR_LOG}</string>
</dict>
</plist>
EOF

        launchctl unload "${PLIST_DEST}" 2>/dev/null || true
        launchctl load -w "${PLIST_DEST}"

        HOSTNAME_LOCAL="$(scutil --get LocalHostName 2>/dev/null || hostname -s)"
        echo "✅ Service launchd installé et démarré : ${PLIST_DEST}"
        echo "   Binaire : ${BUTT_BIN} -H"
        echo "   Logs    : ${OUT_LOG}"
        echo "   Web UI  : http://${HOSTNAME_LOCAL}.local:${WEB_PORT} (ou http://localhost:${WEB_PORT})"
        echo "   Code    : demandé depuis les autres postes, voir ~/.butt_web_token"
        ;;

    uninstall|stop)
        if [ -f "${PLIST_DEST}" ]; then
            launchctl unload -w "${PLIST_DEST}" 2>/dev/null || true
            if [ "$ACTION" = "uninstall" ]; then
                rm -f "${PLIST_DEST}"
                echo "✅ Service launchd désinstallé (${PLIST_DEST})"
            else
                echo "✅ Service launchd arrêté"
            fi
        else
            echo "ℹ️  Aucun service installé dans ${PLIST_DEST}"
        fi
        ;;

    restart)
        launchctl unload "${PLIST_DEST}" 2>/dev/null || true
        launchctl load -w "${PLIST_DEST}"
        echo "✅ Service launchd redémarré"
        ;;

    status)
        launchctl list | grep "${LABEL}" || echo "ℹ️  Service ${LABEL} non actif"
        ;;

    logs)
        tail -n 50 -f "${OUT_LOG}" "${ERR_LOG}"
        ;;

    *)
        echo "Usage: $0 [install|uninstall|stop|restart|status|logs]"
        exit 1
        ;;
esac

