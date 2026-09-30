#!/bin/bash

# Script de création du package .deb pour Debian/Ubuntu
# Usage: ./build_debian_package.sh [version]
#
# Ce script crée un package .deb de BUTT Enhanced avec support AES67 et StereoTool
#
# Prérequis:
# - Système Debian/Ubuntu
# - dpkg-buildpackage installé
# - Toutes les dépendances de build installées (voir debian/control)

set -e

# Couleurs pour l'affichage
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

echo_info() {
    echo -e "${BLUE}ℹ️  $1${NC}"
}

echo_success() {
    echo -e "${GREEN}✅ $1${NC}"
}

echo_warning() {
    echo -e "${YELLOW}⚠️  $1${NC}"
}

echo_error() {
    echo -e "${RED}❌ $1${NC}"
}

# Vérifier qu'on est sur Linux
if [[ "$OSTYPE" != "linux-gnu"* ]]; then
    echo_error "Ce script doit être exécuté sur Linux (Debian/Ubuntu)"
    exit 1
fi

# Vérifier les outils nécessaires
echo_info "Vérification des outils nécessaires..."
for tool in dpkg-buildpackage debhelper; do
    if ! command -v $tool &> /dev/null; then
        echo_error "$tool n'est pas installé. Installez-le avec:"
        echo "  sudo apt-get install dpkg-dev debhelper"
        exit 1
    fi
done
echo_success "Outils nécessaires trouvés"

# Nettoyer les builds précédents
echo_info "Nettoyage des builds précédents..."
rm -rf ../butt-enhanced_*.*.*_*.deb
rm -rf ../butt-enhanced_*.*.*_*.buildinfo
rm -rf ../butt-enhanced_*.*.*_*.changes
rm -rf ../butt-enhanced_*.*.*.tar.gz
rm -rf debian/butt-enhanced
make clean 2>/dev/null || true
echo_success "Nettoyage terminé"

# Vérifier que le SDK StereoTool est disponible (optionnel)
echo_info "Vérification du SDK StereoTool..."
if [ -f "libStereoTool64.so" ]; then
    echo_success "libStereoTool64.so trouvé dans le répertoire racine"
    echo_warning "Note: Le SDK StereoTool n'est PAS inclus dans le package .deb"
    echo_warning "Il doit être installé séparément par l'utilisateur dans /usr/lib/ ou /usr/local/lib/"
elif [ -f "/usr/lib/libStereoTool64.so" ] || [ -f "/usr/local/lib/libStereoTool64.so" ]; then
    echo_success "libStereoTool64.so trouvé dans le système"
else
    echo_warning "libStereoTool64.so non trouvé - StereoTool ne fonctionnera pas sans cette bibliothèque"
    echo_warning "L'utilisateur devra l'installer séparément"
fi

# Générer le script configure si nécessaire
if [ ! -f "configure" ]; then
    echo_info "Génération du script configure..."
    autoreconf -fi
    echo_success "Script configure généré"
fi

# Construire le package
echo ""
echo "=========================================="
echo "  Construction du package .deb"
echo "=========================================="
echo ""

# Utiliser dpkg-buildpackage pour créer le package
echo_info "Construction du package avec dpkg-buildpackage..."
dpkg-buildpackage -b -us -uc

# Trouver le fichier .deb créé
DEB_FILE=$(ls -t ../butt-enhanced_*.deb 2>/dev/null | head -1)

if [ -n "$DEB_FILE" ] && [ -f "$DEB_FILE" ]; then
    echo ""
    echo_success "Package créé avec succès!"
    echo ""
    echo "📦 Fichier: $DEB_FILE"
    echo ""
    echo "Pour installer:"
    echo "  sudo dpkg -i $DEB_FILE"
    echo ""
    echo "Pour corriger les dépendances manquantes:"
    echo "  sudo apt-get install -f"
    echo ""
    echo "⚠️  Important: Le SDK StereoTool (libStereoTool64.so) doit être installé séparément"
    echo "   Placez-le dans /usr/lib/ ou /usr/local/lib/"
    echo ""
else
    echo_error "Échec de la création du package"
    exit 1
fi

