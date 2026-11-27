<p align="center"><img src="app/icons/128x128.png" width="96" alt="YaSimsim"></p>
<h1 align="center">YaSimsim</h1>
<p align="center"><b>Sésame, ouvre-toi… pour votre PC Windows.</b><br>Déverrouillez-le depuis votre Mac avec Touch ID, ou avec le bouton Action de votre Apple Watch.</p>
<p align="center"><a href="README.ar.md">العربية</a> · <b>Français</b> · <a href="README.md">English</a></p>

> **Bêta 0.1.0.** Première version publique de test. Elle fonctionne sur le PC de l’auteur, mais l’association du Mac et la nouvelle configuration de la montre sont encore en test. Gardez votre code PIN ou votre mot de passe sous la main, et signalez les problèmes dans [Issues](https://github.com/dzizozi/yasimsim/issues).

<p align="center"><img src="docs/images/fr-status.png" width="600" alt="YaSimsim sur Windows"></p>

## Ce que fait YaSimsim

| Vous êtes… | Vous faites… | Le PC… |
|---|---|---|
| sur votre **Mac** et voyez le PC verrouillé dans **RustDesk** ou **AnyDesk** | posez le doigt sur **Touch ID** | se déverrouille |
| près du PC avec votre **Apple Watch** | appuyez sur le **bouton Action** | se déverrouille |

- Votre empreinte ne quitte jamais le Mac. Seule une demande de déverrouillage est envoyée, avec un secret propre à ce Mac.
- Le mot de passe Windows est gardé **chiffré sur le PC** (coffre LSA de Windows). Il ne circule jamais sur le réseau.
- Le PC n’écoute que votre **réseau local** et **Tailscale**, jamais Internet.

## Ce qu’il vous faut

- **Windows 10 ou 11** avec un compte à mot de passe (local ou Microsoft). Le code PIN seul ne suffit pas.
- Pour Touch ID : un **Mac avec Touch ID** (macOS 13 ou plus récent) et **RustDesk** ou **AnyDesk**.
- Pour la montre : une **Apple Watch Ultra** (bouton Action) associée à un **iPhone**.
- Les appareils sur le **même réseau**, ou tous sur **[Tailscale](https://tailscale.com)** (gratuit) pour déverrouiller de partout.

## 1. Installer sur Windows (5 minutes)

1. Téléchargez **`YaSimsim-Windows-0.1.0-beta.zip`** dans [Releases](https://github.com/dzizozi/yasimsim/releases) et décompressez-le.
2. Double-cliquez sur **`Install.cmd`**, puis cliquez sur **Oui** dans la fenêtre de Windows.
   *Windows peut afficher « Windows a protégé votre ordinateur » car l’application n’est pas signée par un certificat payant : cliquez sur **Informations complémentaires → Exécuter quand même**.*
3. Tapez deux fois votre **mot de passe Windows** (le mot de passe, pas le PIN). Rien ne s’affiche pendant la saisie. Windows le vérifie avant de l’enregistrer.
4. Quand **`INSTALL-OK`** apparaît, YaSimsim s’ouvre. La page État doit être verte :

<p align="center"><img src="docs/images/fr-status.png" width="520"></p>

> Si vous changez plus tard votre mot de passe Windows, relancez `Install.cmd` et tapez le nouveau.

## 2. Apple Watch (3 minutes)

1. Dans YaSimsim sur le PC : **Apple Watch → Afficher le QR code**. L’iPhone doit être sur le **même Wi-Fi** que le PC.
2. Scannez le code avec **l’appareil photo de l’iPhone** et ouvrez la page.
3. Sur la page :
   - **Installer le raccourci**, puis **Add Shortcut**. Si l’app Fichiers s’ouvre, touchez le fichier.
   - **Activer**, puis **Ouvrir**, puis **Autoriser** pour Rappels. Le code du PC est gardé dans un rappel nommé **YaSimsim** que lit la montre. Ne le supprimez pas.
4. Sur la montre : **Réglages → Bouton Action → Raccourci → YaSimsim**.
5. Verrouillez le PC (**Win + L**) et appuyez sur le bouton Action.

<p align="center"><img src="docs/images/fr-watch.png" width="520"></p>

## 3. Mac avec Touch ID (3 minutes)

1. Téléchargez **`YaSimsim-Mac-0.1.0-beta.zip`** dans [Releases](https://github.com/dzizozi/yasimsim/releases) et décompressez-le.
2. Clic droit sur **`Install YaSimsim.command`** → **Ouvrir** → **Ouvrir**. (Un simple double-clic est bloqué la première fois car l’app n’est pas notarisée par Apple.)
   Une **icône de cadenas** apparaît dans la barre des menus. YaSimsim démarre désormais avec le Mac.
3. Sur le Mac, connectez-vous à votre PC avec **RustDesk** (ou AnyDesk). Le Mac remarque que le PC a YaSimsim et demande un **code d’association**.
4. Dans la fenêtre RustDesk, ouvrez YaSimsim sur le PC : **Associer un appareil → Afficher le code**. Tapez les 6 chiffres sur le Mac. Le code est valable 5 minutes, une seule fois.

<p align="center"><img src="docs/images/fr-pair.png" width="520"></p>

5. Terminé. Désormais, chaque fois que RustDesk montre ce PC **verrouillé**, le Mac demande **Touch ID** et le PC se déverrouille.

> Le Mac n’a pas demandé le code ? Icône de la barre des menus → **Associer un PC par son adresse…**, puis tapez l’adresse affichée sur la page État du PC.

## 4. Gérer vos appareils

**Appareils associés** liste tout ce qui peut déverrouiller le PC, avec le dernier déverrouillage. L’interrupteur met un appareil en pause, la corbeille le supprime.

<p align="center"><img src="docs/images/fr-devices.png" width="520"></p>

**Général** contient la langue (arabe, français, anglais), les mises à jour et les informations légales. YaSimsim cherche une nouvelle version **à chaque ouverture** et se contente de la proposer. Il n’installe jamais rien tout seul.

<p align="center"><img src="docs/images/fr-general.png" width="520"></p>

## Un problème ?

| Ce que vous voyez | Que faire |
|---|---|
| État orange : *Service arrêté* | Redémarrez le PC ou relancez `Install.cmd`. |
| La montre affiche *URL invalide* ou rien ne se passe | Touchez de nouveau **Activer** sur la page de configuration, et vérifiez que le rappel **YaSimsim** existe. |
| La montre affiche *Code incorrect* | Le secret du PC a changé : scannez un nouveau QR code puis **Activer**. |
| *Bloqué 10 minutes* | 5 essais erronés ont eu lieu. Patientez 10 minutes. |
| Le PC refuse et affiche *mot de passe enregistré non accepté* | Vous avez changé le mot de passe Windows : relancez `Install.cmd`. |
| Le Mac ne demande jamais Touch ID | Le PC doit être **verrouillé** et RustDesk au **premier plan**. Vérifiez que le PC figure dans le menu de l’icône. |

Le code PIN et le mot de passe restent utilisables sur l’écran verrouillé. YaSimsim ajoute seulement une option.

## Désinstaller

- **Windows :** double-cliquez sur `Uninstall.cmd` (il retire d’abord l’option de connexion, puis le service et le mot de passe enregistré).
- **Mac :** clic droit sur `Uninstall YaSimsim.command` → **Ouvrir**.
- **iPhone :** supprimez le raccourci **YaSimsim** et le rappel **YaSimsim**.

## Sécurité en bref

- Chaque Mac reçoit **son propre secret** à l’association. Supprimer un appareil n’arrête que lui.
- Le code d’association a 6 chiffres, sert **une fois** pendant **5 minutes**, et 5 erreurs bloquent le PC 10 minutes.
- Le QR code est valable **10 minutes**. Seule l’app YaSimsim installée dans *Program Files* peut le créer.
- Le raccourci de la montre contient un lien secret : quiconque copie le rappel **YaSimsim** pourrait déverrouiller le PC depuis votre réseau. Gardez l’iPhone verrouillé, et désactivez la montre dans **Appareils associés** si le téléphone est perdu.
- N’utilisez YaSimsim que sur des ordinateurs qui vous appartiennent ou que vous êtes autorisé à gérer.

## Compiler depuis les sources

- **Windows :** Visual Studio 2022 Build Tools (C++). Lancez `windows\build.cmd` (service et DLL de connexion), puis `windows\build_app.cmd` (la fenêtre).
- **Mac :** outils en ligne de commande Xcode. Lancez `mac/build_app.sh`.
- **Raccourci montre :** `shortcut/make_shortcut.py`, puis signature sur un Mac avec `shortcuts sign --mode anyone`.

## Licence et crédits

Gratuit et open source sous [licence MIT](LICENSE). © 2026 **Azzeddine EL KHALDI**, conception et développement.
Composants tiers et marques : voir [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). YaSimsim est un projet indépendant, sans lien avec Apple, Microsoft, RustDesk, AnyDesk ou Tailscale.
