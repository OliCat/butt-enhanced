# 🔧 Correction de l'erreur debian/compat

Si vous voyez cette erreur :
```
dh: error: debhelper compat level specified both in debian/compat and in debian/control
```

## Solution

Supprimez le fichier `debian/compat` sur votre machine Debian :

```bash
cd ~/butt-enhanced
rm -f debian/compat
```

Le niveau de compatibilité est maintenant spécifié dans `debian/control` avec `debhelper-compat (= 13)`, ce qui est la méthode moderne recommandée.

## Vérification

Après suppression, vérifiez que le fichier n'existe plus :

```bash
ls -la debian/compat
# Devrait afficher: No such file or directory
```

Puis relancez :

```bash
dpkg-buildpackage -b -us -uc
```

---

**Note**: Le fichier `debian/compat` a été supprimé du dépôt, mais si vous avez une ancienne version de l'archive, il peut encore être présent. Supprimez-le manuellement.

