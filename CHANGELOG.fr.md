# Nouveautés

## 1.6.1 (2026-11-30)

Sailcast dans la voiture : avec Sailplay (CarPlay sans fil pour Sailfish OS), vous parcourez et lancez vos épisodes sur l’écran de la voiture. Merci à Boris Solodki pour l’intégration de Sailplay.

### Nouveautés

- **Écran de la voiture (Sailplay) :** avec Sailplay (CarPlay sans fil pour Sailfish OS), Sailcast propose ses épisodes sur l’écran de la voiture – Reprendre l’écoute, Nouveaux épisodes, Liste de lecture, Podcasts et une recherche ; touchez un épisode pour le lire. La version du Jolla Store l’a aussi : Sailcast n’a pas besoin de profil de bac à sable supplémentaire pour cela
- **Barre de progression sur les télécommandes :** la durée et la position de l’épisode sont transmises à MPRIS, et Seek/SetPosition se déplacent dans l’épisode – la barre de progression de l’écran de la voiture (et d’autres télécommandes) fonctionne

### Modifications

- **Rien n’est demandé sur le téléphone pendant que vous êtes en voiture :** un épisode choisi sur l’écran de la voiture n’ouvre jamais de question sur le téléphone (diffuser un fichier de la carte mémoire via les données mobiles, lire une vidéo via les données mobiles). Il se lit quand c’est possible – en Wi-Fi, la version audio d’une vidéo –, sinon l’écran de la voiture indique pourquoi. Les épisodes dont le fichier se trouve sur une carte mémoire absente le signalent déjà dans la liste. Les longues listes se chargent page par page, et les pochettes ne sont chargées que pour les lignes affichées dans la voiture

## 1.6 (2026-11-29)

Sailcast peut désormais garder vos podcasts sur la carte mémoire – et vous dit où se trouve chaque fichier. Des fichiers pour d’autres lecteurs et scripts, un lecteur vidéo reconstruit et beaucoup de petites corrections. Merci à toutes celles et ceux qui ont signalé des problèmes sur le forum !

### Nouveautés

- **Carte mémoire comme emplacement de téléchargement :** choisissez par podcast (ou pour tous) si les téléchargements vont sur le téléphone, dans le dossier Music ou sur la carte mémoire (`<carte>/Podcasts/<podcast>` ou un dossier de votre choix, visible par d’autres lecteurs). Sailcast sait de quelle carte il s’agit : une autre carte n’est jamais utilisée sans demander, et rien sur la carte n’est supprimé automatiquement quand la carte est absente ou que Sailcast n’est pas sûr
- **« Où sont mes podcasts ? » :** une page qui montre combien de téléchargements se trouvent sur le téléphone, dans le dossier Music et sur la carte mémoire, l’espace libre et, par podcast, où sont ses fichiers ; touchez un podcast pour l’ouvrir, maintenez-le pour ses paramètres d’emplacement ou pour déplacer ses téléchargements ; accessible depuis les paramètres de téléchargement et la tuile d’espace libre
- **Une autre carte mémoire :** si vous insérez une autre carte, Sailcast demande quoi faire des anciennes entrées ; les téléchargements vers la carte attendent votre décision
- **Entrées d’une carte disparue :** les téléchargements sur une carte mémoire qui n’est plus insérée ni utilisée (défectueuse, formatée) peuvent être retirés dans Paramètres → Téléchargements ; les fichiers ne sont jamais touchés
- **Lecture sans la carte :** carte retirée, un épisode est diffusé en streaming (en données mobiles, Sailcast demande d’abord) ; la liste de lecture saute ce qui ne peut pas être lu et le lecteur dit pourquoi
- **Déplacer les téléchargements :** déplace les téléchargements entre le téléphone, le dossier Music et la carte mémoire – pour un ou plusieurs podcasts – avec progression, arrêt et résumé. Les fichiers sont copiés et vérifiés avant que les anciens soient supprimés ; l’épisode en cours et les téléchargements actifs sont ignorés ; les vidéos ne sont pas encore déplacées vers ou depuis la carte. Ensuite, les listes de lecture et les pochettes des podcasts déplacés sont écrites par petites étapes, pour que l’écran reste utilisable ; si un épisode reste parce qu’il est dans le lecteur, la boîte de dialogue et la bannière le nomment
- **Votre propre dossier sur la carte mémoire :** choisissez le dossier des téléchargements sur la carte (par exemple `Audio/Podcasts`, jusqu’à quatre niveaux) en le saisissant ou avec le sélecteur de dossier ; les téléchargements déjà sur la carte peuvent y être déplacés – sur la même carte ils sont seulement renommés, cela prend quelques secondes, pas des minutes ; la ligne figure aussi dans les paramètres de chaque podcast sur la carte (elle y indique qu’un changement s’applique à tous les podcasts), « Où sont mes podcasts ? » montre le dossier et ce qui reste dans les anciens dossiers, « Réanalyser le dossier » y cherche aussi
- **Français :** Sailcast parle français – merci à Gwilherm Baudic (gbaudic) pour la traduction
- **Emplacement de téléchargement à l’abonnement :** la boîte de dialogue d’abonnement demande où vont les téléchargements du nouveau podcast (selon le paramètre global, téléphone, dossier Music ou carte mémoire)
- **Ne plus conserver :** tout téléchargement conservé peut redevenir un téléchargement normal (menu de l’épisode, ou tous ceux d’un podcast dans ses paramètres). Pour un fichier qui provient d’une archive de podcast, la boîte de dialogue avertit que le nettoyage peut alors le supprimer – et qu’une sauvegarde qui reflète le dossier (comme rclone sync) le perd aussi. Sailcast distingue une seule fois, en arrière-plan, lors de la mise à jour depuis une ancienne version, les copies d’archive des fichiers que vous avez conservés vous-même. « Conserver » ne demande que si le fichier est déplacé dans le dossier Music ou Vidéos (ou pour tout un podcast) ; sinon une courte note indique qu’il est conservé. « Ne jamais supprimer pour » s’appelle désormais « Ne jamais supprimer les épisodes lus »
- **Fichiers pour d’autres lecteurs et scripts :** chaque dossier de podcast dans Music (et sur la carte) reçoit une liste de lecture (`<podcast>.m3u8`) et une pochette (`folder.jpg`) ; un fichier à vous n’est jamais modifié
- **Réanalyser le dossier :** après avoir ajouté ou supprimé des fichiers avec un gestionnaire de fichiers, un script ou un autre lecteur, un appui met la liste en accord avec le dossier (téléphone, dossier Music et carte). Il trouve aussi les fichiers copiés à la main, nommés comme Sailcast les nomme (`<date> <titre>.mp3`), même avant le premier téléchargement
- **Paramètres du podcast en trois sections :** Téléchargements, Fichiers et Nettoyage. « Fichiers » montre où se trouve le podcast et ses dossiers (un appui copie le chemin) ; la page du podcast affiche l’emplacement de téléchargement sous « A propos de ce podcast »
- **Nettoyage automatique :** une page qui montre ce qui se passe en ce moment avec vos téléchargements (conservés, protégés, pas encore écoutés, écoutés et quand le nettoyage les supprime) et liste exactement ce qui est supprimé automatiquement – et ce qui ne l’est jamais. La page de l’épisode indique quand cet épisode sera supprimé, ou pourquoi il ne le sera pas
- **Afficher les épisodes masqués :** une entrée du menu déroulant de Nouveaux épisodes affiche pour l’instant les épisodes des podcasts masqués (« affichés ci-dessous » dans la ligne, un discret « masqué » sur les épisodes ; désactivé au prochain démarrage)
- **Noms des listes de lecture :** la liste de lecture d’un dossier de podcast n’a plus de `#`, `'`, `%` ou `&` dans son nom (l’indexeur ratait certaines listes) ; une ancienne liste de Sailcast est remplacée
- **Notes d’épisode avec HTML doublé :** certains flux encodent leurs notes deux fois, si bien que `<p>` ou `<strong>` apparaissaient comme texte visible. Ces balises (noms connus uniquement) redeviennent de la mise en forme ; un « < » dans le texte courant reste tel quel. Aussi : le filtre des Téléchargements masque la barre du lecteur quand le clavier est ouvert, et les longs titres de podcasts sur la page de stockage tiennent sur deux lignes.
- **Tri dans « Où sont mes podcasts ? » :** l’ordre (par taille, A–Z, par emplacement) est une ligne dans l’en-tête de la liste comme sur la page Téléchargements ; « Par emplacement » regroupe les podcasts sous Téléphone, dossier Music, carte mémoire et plusieurs endroits. La recherche dans les téléchargements s’appelle « Rechercher » partout ; le nombre d’épisodes vient en premier dans la ligne de statistiques d’un podcast
- **Où se trouve chaque téléchargement :** la page de l’épisode, la page Téléchargements et les listes montrent où est un fichier (téléphone, dossier Music, carte)
- **Abonnement :** choisissez combien d’anciens épisodes garder comme non écoutés (tous, ou seulement les 1, 3 ou 5 plus récents) ; les autres comptent comme écoutés sur ce téléphone uniquement. Après l’abonnement, une bannière le dit, avec « Ouvrir »
- **Annuler un téléchargement d’un seul appui :** le téléchargement s’affiche dans sa propre ligne bleue avec un ✕ ; « Annuler téléchargement » est en haut du menu de l’épisode
- **Le lecteur se ferme tout seul :** quand le dernier épisode se termine et que rien ne suit, la barre du lecteur disparaît (interrupteur dans les paramètres ; « Fin d'épisode » de la minuterie de sommeil la ferme aussi)
- **Lecteur vidéo reconstruit :** une seule image qui vous suit entre la page de l’épisode et la barre du lecteur

### Modifications

- **Se désabonner :** un podcast avec beaucoup de téléchargements est retiré par étapes avec une courte page « Suppression … » au lieu de figer l’application ; la boîte de dialogue dit où sont les fichiers (téléphone, dossier Music, carte) et ce qui reste sur la carte
- **Noms :** « Enregistrer dans Music » devient **« Conserver dans le dossier Music »** – les épisodes conservés ne sont jamais supprimés par Sailcast
- « Remplacer les noms » (journal et partage) reconnaît aussi les noms d’hôte en majuscules et les textes avec `&amp;`
- **La carte mémoire dans les listes** s’affiche comme « SD · 65 Mo » devant la taille (« SD ✕ » quand la carte est retirée) au lieu d’un symbole ; le dossier Music n’a pas de marque
- Les paramètres du podcast disent pourquoi rien ne peut être déplacé (téléchargements conservés, l’épisode en cours)
- Un téléchargement s’affiche comme texte dans sa propre ligne au lieu d’un deuxième anneau ; le « · » en fin de ligne dans la liste des podcasts a disparu

### Corrections

- **Les téléchargements déplacés ou supprimés hors de l’application** (un dossier renommé, des fichiers supprimés avec un gestionnaire de fichiers) ne comptent plus comme téléchargés, ne sont plus diffusés à la place et n’affichent plus « 0 Mo » ; les épisodes de la liste de lecture ne sont pas sautés, et l’application le remarque dès que vous lancez la lecture ou touchez ➕
- **Chaque suppression automatique est visible :** dans le journal avec podcast et titre, et après « Supprimer les lus » avec un court message (nombre et taille)
- Les paramètres du podcast montrent le vrai dossier (et un appui copie le chemin)
- **Page Téléchargements :** les épisodes conservés et archivés en fin de liste sont de nouveau accessibles – « Conservés et archivés › » y mène et le défilement y arrive ; ils ont le menu d’épisode normal
- **« Tout télécharger » sur un long podcast figeait le téléphone** (« ne répond pas ») – le travail se fait par petites étapes, et « Annuler tous les téléchargements » est rapide
- **La page Podcasts saccadait après un abonnement** (huit listes rechargeaient les mêmes données à chaque fois)
- Terminer un téléchargement sur la carte mémoire ne fige plus tout l’écran (il attendait la carte ; maintenant un processus en arrière-plan s’en charge)
- Le coin de l’icône de l’application
- **Se désabonner d’un très gros podcast figeait l’écran pendant presque une seconde** – cela se fait maintenant par petites étapes avec un court écran « Suppression … »
- **« Supprimer les lus » dit pourquoi quelque chose est resté** (carte mémoire non disponible, dans la liste de lecture, en cours de lecture) ; les épisodes sur une carte mémoire absente le disent dans leur ligne et sur la page Téléchargements
- **Sans réseau, le lecteur dit « Pas de connexion réseau »** au lieu d’une erreur technique, et ne réessaie pas en vain
- Passer à l’épisode suivant et terminer un téléchargement ne bloquent plus l’écran

### Problèmes connus

- Changer la vitesse de lecture pendant une vidéo fait brièvement sauter l’image en avant et en arrière

