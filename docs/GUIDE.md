MBAAWKA — suite de mastering
Made By Diagnostic Music (Khus)
=============================================

MBAAWKA (« la force » en pulaar) termine un morceau : il le rend clair, soudé, large
et aussi fort qu'il le faut pour la plateforme où il sera écouté, sans dépasser la
crête réelle permise. Il fonctionne en VST3 32 et 64 bits (Cubase 5 et plus récents).


Où le placer dans Cubase 5
--------------------------
Sur la piste « Stereo Out » : Mixer > Stereo Out > Inserts > dernier insert libre.
MBAAWKA doit être le DERNIER effet : son limiteur protège la sortie.
La latence (environ 6 ms) est compensée automatiquement par Cubase.


Démarrage rapide (3 clics)
--------------------------
1. Assistant Perfect : choisissez le Style (Afro, Mbalax, Rap, Pop, Acoustique, Électro)
   et, dans le panneau VOLUME, la Cible (Spotify, YouTube, Apple Music…).
2. Lancez la lecture du passage le plus fort (le refrain) et cliquez sur
   « Analyser mon mix ». MBAAWKA écoute (au moins 10 s, idéalement 40 s), puis essaie
   toute la chaîne sur ce qu'il a entendu pour trouver le bon réglage.
3. Écoutez. Le bouton « Comparer » fait entendre le mix d'origine AU MÊME VOLUME :
   vous jugez le son, pas le volume. L'Intensité dose les corrections, « Annuler »
   revient en arrière.


Les cibles des plateformes
--------------------------
Les plateformes remettent toutes les chansons au même volume (LUFS intégré).
Un master plus fort que la cible est simplement baissé : inutile d'écraser le son.

  Spotify, YouTube, Tidal, Amazon, SoundCloud     -14 LUFS   -1 dBTP
  Deezer                                           -15 LUFS   -1 dBTP
  Apple Music                                      -16 LUFS   -1 dBTP
  Réseaux sociaux                                  -14 LUFS   -1 dBTP
  Radio / TV (EBU R128)                            -23 LUFS   -1 dBTP
  Club / CD fort                                    -9 LUFS   -1 dBTP
  Morceau de référence                  le volume de votre référence

Le panneau VOLUME dit en clair ce que fera la plateforme : « Spotify baissera votre
morceau de 3,2 dB », « Parfait pour Spotify », etc.


Les modules (de gauche à droite, dans l'ordre du signal)
--------------------------------------------------------
CORRECTION  EQ de mastering en Mid/Side :
            Basses (plateau), Bas-médium (la boue, 200–500 Hz), Haut-médium (la présence
            et la dureté, 2–5 kHz), Air (plateau aigu), Pente (tout le spectre bascule
            autour de 1 kHz), Coupe-sub (enlève les infra-basses inaudibles).
            Chaque bande agit partout (Stéréo), au centre (voix, kick, basse) ou sur les
            côtés (largeur, réverbe).
DYNAMIQUE   Glue : compresseur de bus qui soude le mix (1 à 2 dB suffisent).
            Graves dynamiques : tiennent le kick et la basse quand ils sautent.
            Aigus dynamiques : calment cymbales et « s » quand ils piquent.
STÉRÉO      Largeur de l'image, et Basses mono (sous 100–120 Hz : plus de punch, aucun
            souci en club, sur vinyle ou au téléphone).
CHALEUR     La couleur d'une bande, d'une lampe ou d'une console, sans repliement.
SORTIE      Puissance (c'est elle qui donne le volume), Clipper suréchantillonné 4x
            (rase les crêtes pointues avant le limiteur), Plafond en crête réelle (dBTP),
            limiteur true peak à anticipation (Transparent, Punch, Fort), Dither.


Les écoutes
-----------
Comparer   l'original au volume du master.
Delta      seulement ce que le clipper et le limiteur enlèvent : si vous y entendez de la
           musique claire, c'est trop fort.
Mono       pour vérifier que rien ne disparaît.
Référence  le morceau de référence, au volume de votre master, calé sur le curseur.
Ces écoutes ne sont jamais sauvegardées : un projet s'ouvre toujours sur le master.
Un message rouge clignote tant que vous n'écoutez pas le master.


Morceau de référence
--------------------
« Charger une référence… » (WAV, AIFF, FLAC, MP3, OGG). MBAAWKA mesure son volume, sa
dynamique et son équilibre. Choisissez la cible « Morceau de référence » : l'Assistant
vise alors son équilibre tonal, sa largeur et son volume.


Les mesures
-----------
Intégré, Instant (400 ms), Court terme (3 s), Plage LRA, Crête réelle (true peak 4x),
PLR (crête moins volume) : conformes à l'ITU-R BS.1770-4 et à l'EBU R128 (vérifiés avec
les signaux de test EBU Tech 3341 et 3342). « Remise à zéro » recommence la mesure
intégrée (au début du morceau).


Exporter
--------
Cubase 5 : Fichier > Exporter > Mixage audio. Pour le streaming, exportez en WAV 24 bits
(Dither : « 24 bits ») ou en 32 bits flottants (Dither : « Sans »). Pour un CD, 16 bits
(Dither : « 16 bits »). Vérifiez que l'écoute est sur le master (pas de message rouge).


Hors ligne et mises à jour
--------------------------
Tout MBAAWKA fonctionne sans Internet. Seule la recherche de mise à jour utilise
Internet : quand l'ordinateur est connecté, MBAAWKA regarde sur GitHub
(github.com/abdoulhamadywone-dot/mbaawka) s'il existe une nouvelle version.
En bas à gauche : « À jour », « hors ligne » ou « Nouvelle version » (un clic la
télécharge et ouvre l'installateur ; fermez Cubase avant de cliquer sur Suivant).


Langues
-------
Français, English, Pulaar, العربية (menu Langue). Les textes peuvent être corrigés dans
C:\ProgramData\Diagnostic Music\MBAAWKA\i18n\ff.json (puis rouvrir MBAAWKA).
