# Audio Toggle

Une petite icône dans la zone de notification de Windows : **un clic bascule la sortie son** (enceintes ↔ casque, par exemple).

*A tiny Windows tray icon that switches the default audio output with one click.*

## Fonctions

- **Clic gauche** : passe à la sortie suivante. La sortie change pour tout : sons système, multimédia et communications (Discord, Teams…).
- **Clic droit** : choisir directement une sortie, choisir les **« sorties alternées par le clic »** (si moins de 2 sont cochées, le clic alterne entre toutes les sorties actives), paramètres de son, lancement au démarrage, quitter.
- L'icône montre la sortie active : **enceinte**, **casque** ou **écran** (HDMI/DisplayPort), en **bleu** pour la 1re sortie du cycle et en **orange** pour la 2e. L'info-bulle indique la sortie actuelle et la suivante.
- L'icône suit les changements faits ailleurs (Paramètres, périphérique branché ou débranché).

## Ultra léger

- C natif + Win32/COM, **aucun runtime** : un seul `.exe` d'environ 160 Ko (icônes comprises).
- **≈ 2 Mo de mémoire, 0 % de processeur au repos** : pas de sondage, Windows prévient l'application quand la sortie change.
- Aucun droit administrateur, aucune connexion réseau, réglages dans `HKCU\Software\AudioToggle`.

## Installation

1. Téléchargez `AudioToggle.exe` dans les [Releases](../../releases).
2. Lancez-le (ou posez `install.ps1` à côté et exécutez-le : copie dans `%LOCALAPPDATA%\Programs`, raccourci dans le menu Démarrer).
3. Clic droit sur l'icône › **Lancer au démarrage de Windows**.

Ligne de commande : `AudioToggle.exe --status | Out-String` (liste des sorties), `AudioToggle.exe --next` (bascule sans l'icône, pratique pour un raccourci clavier).

## Compiler

```powershell
winget install zig.zig
.\build.ps1        # -> bin\AudioToggle.exe
```

Le changement de sortie utilise l'interface `IPolicyConfig`, non documentée mais utilisée par Windows lui-même (stable depuis Windows 7).

## Licence

MIT
