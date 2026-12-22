#!/bin/bash
# Script de création du package .deb pour Debian 12/13 (ou préparation d'archive depuis macOS)
# Usage: ./build_debian_package.sh
#
# Sur Linux (Debian/Ubuntu) : compile BUTT Enhanced + Web UI et génère ../butt-enhanced_*.deb
# Sur macOS (Darwin)         : compile web-ui/dist et génère build/butt-enhanced-debian-src.tar.gz

set -e

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m'

echo_info()    { echo -e "${BLUE}ℹ️  $1${NC}"; }
echo_success() { echo -e "${GREEN}✅ $1${NC}"; }
echo_warning() { echo -e "${YELLOW}⚠️  $1${NC}"; }
echo_error()   { echo -e "${RED}❌ $1${NC}"; }

ROOT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT_DIR"

# 1. Compilation de la Web UI React si npm est disponible (sinon réutilise web-ui/dist pré-compilé)
if [ -d "web-ui" ]; then
    if command -v npm >/dev/null 2>&1 && [ -d "web-ui/node_modules" ]; then
        echo_info "Compilation de la Web UI React (web-ui/dist)..."
        (cd web-ui && npm run build)
        echo_success "Web UI compilée dans web-ui/dist"
    elif [ -f "web-ui/dist/index.html" ]; then
        echo_success "Web UI pré-compilée détectée (web-ui/dist/index.html)"
    else
        echo_warning "web-ui/dist/index.html introuvable et npm/node_modules absents"
    fi
fi

# 2. Mode macOS : préparer l'archive source prête pour le serveur Debian (sans Node.js requis sur Debian)
if [[ "$OSTYPE" == "darwin"* ]]; then
    echo ""
    echo "=================================================="
    echo "  Préparation de l'archive source Debian (macOS)"
    echo "=================================================="
    echo ""

    for required in debian/control debian/rules debian/changelog services/butt-enhanced.service web-ui/dist/index.html; do
        if [ ! -e "$required" ]; then
            echo_error "Fichier requis manquant : $required"
            exit 1
        fi
    done

    mkdir -p build
    ARCHIVE_REL="build/butt-enhanced-debian-src.tar.gz"
    ARCHIVE_ABS="${ROOT_DIR}/${ARCHIVE_REL}"
    PARENT_DIR="$(dirname "$ROOT_DIR")"
    DIR_NAME="$(basename "$ROOT_DIR")"

    echo_info "Création de l'archive ${ARCHIVE_REL} (sans .o macOS, node_modules ni fichiers AppleDouble)..."
    rm -f "${ARCHIVE_ABS}"

    COPYFILE_DISABLE=1 tar -C "$PARENT_DIR" -czf "${ARCHIVE_ABS}.tmp" \
        --exclude="${DIR_NAME}/.git" \
        --exclude="${DIR_NAME}/build" \
        --exclude="${DIR_NAME}/web-ui/node_modules" \
        --exclude="${DIR_NAME}/autom4te.cache" \
        --exclude="${DIR_NAME}/docs" \
        --exclude="${DIR_NAME}/dev" \
        --exclude="${DIR_NAME}/config.h" \
        --exclude="${DIR_NAME}/config.log" \
        --exclude="${DIR_NAME}/config.status" \
        --exclude="${DIR_NAME}/Makefile" \
        --exclude="${DIR_NAME}/src/Makefile" \
        --exclude="${DIR_NAME}/po/Makefile" \
        --exclude="${DIR_NAME}/src/butt" \
        --exclude="${DIR_NAME}/libStereoTool64.dylib" \
        --exclude="${DIR_NAME}/src/.deps" \
        --exclude="${DIR_NAME}/src/FLTK/.deps" \
        --exclude="${DIR_NAME}/configure~" \
        --exclude="scripts/*.wav" \
        --exclude="scripts/*.pkf" \
        --exclude="*.Po" \
        --exclude="*.o" \
        --exclude="*.tar.gz" \
        --exclude=".DS_Store" \
        "$DIR_NAME"

    mv "${ARCHIVE_ABS}.tmp" "${ARCHIVE_ABS}"
    ARCHIVE_SIZE="$(du -sh "${ARCHIVE_ABS}" | awk '{print $1}')"

    echo ""
    echo_success "Archive source Debian prête : ${ARCHIVE_REL} (${ARCHIVE_SIZE})"
    echo ""
    echo "Sur le serveur Debian 12/13 (ex. PC Linux OBS) :"
    echo "  tar -xzf butt-enhanced-debian-src.tar.gz && cd ${DIR_NAME}"
    echo "  sudo apt-get update && sudo apt-get install -y dpkg-dev debhelper build-essential \\"
    echo "    autotools-dev autoconf automake libtool pkg-config libfltk1.3-dev \\"
    echo "    portaudio19-dev libmp3lame-dev libvorbis-dev libogg-dev libflac-dev \\"
    echo "    libopus-dev libsamplerate0-dev libdbus-1-dev libssl-dev \\"
    echo "    libcurl4-openssl-dev libportmidi-dev gettext libx11-dev"
    echo "  ./build_debian_package.sh"
    echo ""
    exit 0
fi

# 3. Mode Linux (Debian/Ubuntu) : construction directe du .deb
if [[ "$OSTYPE" != "linux-gnu"* ]]; then
    echo_error "Système non supporté : $OSTYPE (attendu linux-gnu ou darwin)"
    exit 1
fi

echo_info "Vérification des outils de packaging Debian..."
for tool in dpkg-buildpackage dh autoreconf; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo_error "Outil manquant : $tool"
        echo "Installez les dépendances avec :"
        echo "  sudo apt-get update && sudo apt-get install -y dpkg-dev debhelper build-essential autoconf automake libtool"
        exit 1
    fi
done
echo_success "Outils Debian disponibles"

# Nettoyage des builds précédents et d'éventuels artefacts macOS
echo_info "Nettoyage des artefacts de compilation précédents..."
rm -f ../butt-enhanced_*.deb ../butt-enhanced_*.buildinfo ../butt-enhanced_*.changes ../butt-enhanced_*.ddeb
rm -rf debian/butt-enhanced
find src -name '*.o' -delete 2>/dev/null || true
rm -rf src/.deps src/FLTK/.deps 2>/dev/null || true
rm -f src/butt config.h config.log config.status Makefile src/Makefile po/Makefile 2>/dev/null || true
rm -rf autom4te.cache 2>/dev/null || true
chmod +x debian/rules
echo_success "Nettoyage terminé"

# Vérifier le SDK StereoTool sur Linux (optionnel au build)
echo_info "Vérification du SDK StereoTool..."
if [ -f "/usr/lib/libStereoTool64.so" ] || [ -f "/usr/local/lib/libStereoTool64.so" ] || [ -f "/usr/lib/x86_64-linux-gnu/libStereoTool64.so" ] || [ -f "/usr/lib/aarch64-linux-gnu/libStereoTool64.so" ]; then
    echo_success "libStereoTool64.so trouvé sur le système"
else
    echo_warning "libStereoTool64.so non trouvé - chargement dynamique optionnel au runtime"
fi

# Régénérer configure si absent ou si configure.ac a été modifié
if [ ! -f "configure" ] || [ "configure.ac" -nt "configure" ]; then
    echo_info "Génération des scripts autotools (autoreconf -fi)..."
    autoreconf -fi
    echo_success "Scripts autotools générés"
fi

echo ""
echo "=========================================="
echo "  Construction du package .deb"
echo "=========================================="
echo ""

dpkg-buildpackage -b -us -uc

DEB_FILE="$(ls -t ../butt-enhanced_*.deb 2>/dev/null | head -n 1)"

if [ -n "$DEB_FILE" ] && [ -f "$DEB_FILE" ]; then
    echo ""
    echo_success "Package Debian créé avec succès : $DEB_FILE"
    echo ""
    echo "Contenu du package :"
    dpkg -c "$DEB_FILE" | head -n 40
    echo ""
    echo "Pour installer :"
    echo "  sudo apt install -y $DEB_FILE"
    echo ""
    echo "Pour activer le daemon Headless + Web UI (port 8080) :"
    echo "  systemctl --user enable --now butt-enhanced.service"
    echo ""
    echo "Rappel StereoTool (optionnel) :"
    echo "  sudo cp libStereoTool64.so /usr/local/lib/ && sudo ldconfig"
    echo ""
else
    echo_error "Échec de la création du package .deb"
    exit 1
fi
