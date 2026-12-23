@echo off
rem  === ELEMENT 1/3 : la MATRICE DE JEU - VARIANTE "MENU DE JEUX" ===
rem  Meme sketch que compiler-jeu-duel.bat, mais compile avec PROTOCOLE_H=0 :
rem  on retrouve le comportement historique (attract + menu, le SELECTEUR
rem  fait defiler les jeux, un bouton joueur lance la partie) au lieu de
rem  l'experience guidee "Preuve d'humanite".
rem  Build dans son propre dossier (suffixe -jeux) : cette variante et la
rem  version PROTOCOLE H ne se marchent pas dessus.
rem  Port detecte automatiquement ; pour l'imposer : compiler-jeu-duel-jeux.bat COM6
call "%~dp0compiler.bat" "matrice_duel" esp32:esp32:esp32s3 "%~1" "-DPROTOCOLE_H=0" "-jeux"
