/*
 * What the application says: see words.h. One entry a text, in English, French,
 * German, Italian and Spanish. The first is the one the sources give to say();
 * %s, %d and line breaks are the same in all (tests/words_test.py).
 */
#include "words.h"

#include <string.h>

int language = ENGLISH;
const char *const language_codes[LANGUAGES + 1] = {"", "en", "fr", "de", "it", "es"};
const char *const language_names[LANGUAGES + 1] = {"", "English", "Français", "Deutsch", "Italiano", "Español"};

static const char *const words[][LANGUAGES] = {
    /* The window: the game */
    {"Language", "Langue", "Sprache", "Lingua", "Idioma"},
    {"For the launcher and the game.", "Pour le lanceur et le jeu.", "Für den Launcher und das Spiel.", "Per il launcher e il gioco.",
     "Para el lanzador y el juego."},
    {"To change it, the game starts again.", "Pour la changer, le jeu redémarre.", "Beim Ändern startet das Spiel neu.",
     "Per cambiarla, il gioco si riavvia.", "Al cambiarlo, el juego se reinicia."},
    {"Change the language?", "Changer de langue ?", "Sprache ändern?", "Cambiare lingua?", "¿Cambiar de idioma?"},
    {"The game starts again in the new language. What was not saved in the game is lost.",
     "Le jeu redémarre dans la nouvelle langue. Ce qui n'a pas été sauvegardé dans le jeu est perdu.",
     "Das Spiel startet in der neuen Sprache neu. Was nicht im Spiel gespeichert wurde, geht verloren.",
     "Il gioco si riavvia nella nuova lingua. Ciò che non è stato salvato nel gioco andrà perso.",
     "El juego se reinicia en el nuevo idioma. Lo que no se haya guardado en el juego se perderá."},
    {"Change it", "Changer", "Ändern", "Cambia", "Cambiar"},
    {"Game: %s", "Jeu : %s", "Spiel: %s", "Gioco: %s", "Juego: %s"},
    {"Choose your copy of the European game (.nds) to begin.", "Choisis ta copie du jeu européen (.nds) pour commencer.",
     "Wähle zuerst deine Kopie des europäischen Spiels (.nds).", "Per iniziare, scegli la tua copia del gioco europeo (.nds).",
     "Para empezar, elige tu copia del juego europeo (.nds)."},
    {"Change ROM…", "Changer de ROM…", "ROM wechseln…", "Cambia ROM…", "Cambiar ROM…"},
    {"Choose the ROM…", "Choisir la ROM…", "ROM wählen…", "Scegli la ROM…", "Elegir la ROM…"},
    {"Quit", "Quitter", "Beenden", "Esci", "Salir"},
    {"Play", "Jouer", "Spielen", "Gioca", "Jugar"},
    {"Close", "Fermer", "Schließen", "Chiudi", "Cerrar"},
    {"The game goes on; a change is seen at once.", "Le jeu continue ; un changement se voit tout de suite.",
     "Das Spiel läuft weiter; Änderungen sind sofort sichtbar.", "Il gioco continua; ogni modifica si vede subito.",
     "El juego continúa; los cambios se ven al momento."},
    {"Settings", "Réglages", "Einstellungen", "Impostazioni", "Ajustes"},
    {"View", "Présentation", "Ansicht", "Vista", "Vista"},
    {"Sound", "Son", "Ton", "Suono", "Sonido"},
    {"Controls", "Commandes", "Steuerung", "Comandi", "Controles"},

    /* The picture and the sound */
    {"3D resolution", "Résolution 3D", "3D-Auflösung", "Risoluzione 3D", "Resolución 3D"},
    {"Window", "Fenêtre", "Fenster", "Finestra", "Ventana"},
    {"Screens", "Écrans", "Bildschirme", "Schermi", "Pantallas"},
    {"Greyed: no effect with the current choices.", "En gris : sans effet avec les autres choix actuels.",
     "Grau: ohne Wirkung bei der jetzigen Auswahl.", "In grigio: senza effetto con le scelte attuali.",
     "En gris: sin efecto con las opciones actuales."},
    {"24-bit Colours", "Couleurs 24 bits", "24-Bit-Farben", "Colori a 24 bit", "Colores de 24 bits"},
    {"Texture and Text Smoothing", "Lissage des textures et textes", "Textur- und Textglättung", "Smussatura di texture e testi",
     "Suavizado de texturas y textos"},
    {"Screens Side by Side", "Écrans côte à côte", "Bildschirme nebeneinander", "Schermi affiancati", "Pantallas una al lado de la otra"},
    {"Upper Screen in 16:9", "Écran du haut en 16:9", "Oberer Bildschirm in 16:9", "Schermo superiore in 16:9", "Pantalla superior en 16:9"},
    {"Lower Screen in 16:9", "Écran du bas en 16:9", "Unterer Bildschirm in 16:9", "Schermo inferiore in 16:9", "Pantalla inferior en 16:9"},
    {"In 16:9, Stretch Menus and Dialogues", "En 16:9, étirer les menus et dialogues", "In 16:9 Menüs und Dialoge strecken",
     "In 16:9, allarga menu e dialoghi", "En 16:9, estirar menús y diálogos"},
    {"Upper in 16:9: Lower Screen in its Corner", "Haut en 16:9 : écran du bas dans un coin", "Oben in 16:9: unterer in der Ecke",
     "Superiore in 16:9: inferiore in un angolo", "Superior en 16:9: inferior en una esquina"},
    {"Upper in 16:9: Hide the Lower Screen", "Haut en 16:9 : cacher l'écran du bas", "Oben in 16:9: unteren ausblenden",
     "Superiore in 16:9: nascondi l'inferiore", "Superior en 16:9: ocultar la inferior"},
    {"Full Screen", "Plein écran", "Vollbild", "Schermo intero", "Pantalla completa"},
    {"Sound On", "Son activé", "Ton an", "Suono attivo", "Sonido activado"},
    {"Volume: %d%%", "Volume : %d %%", "Lautstärke: %d %%", "Volume: %d%%", "Volumen: %d %%"},
    {"3D Resolution: Native (DS)", "Résolution 3D : native (DS)", "3D-Auflösung: nativ (DS)", "Risoluzione 3D: nativa (DS)",
     "Resolución 3D: nativa (DS)"},
    {"3D Resolution × 2", "Résolution 3D × 2", "3D-Auflösung × 2", "Risoluzione 3D × 2", "Resolución 3D × 2"},
    {"3D Resolution × 4", "Résolution 3D × 4", "3D-Auflösung × 4", "Risoluzione 3D × 4", "Resolución 3D × 4"},
    {"Native (DS)", "Native (DS)", "Nativ (DS)", "Nativa (DS)", "Nativa (DS)"},
    {"Normal Size", "Taille normale", "Normale Größe", "Dimensioni normali", "Tamaño normal"},
    {"Size × 1.5", "Taille × 1,5", "Größe × 1,5", "Dimensioni × 1,5", "Tamaño × 1,5"},
    {"Size × 2", "Taille × 2", "Größe × 2", "Dimensioni × 2", "Tamaño × 2"},
    {"Size × 3", "Taille × 3", "Größe × 3", "Dimensioni × 3", "Tamaño × 3"},

    /* The menus */
    {"File", "Fichier", "Datei", "File", "Archivo"},
    {"Help", "Aide", "Hilfe", "Aiuto", "Ayuda"},
    {"Settings…", "Réglages…", "Einstellungen…", "Impostazioni…", "Ajustes…"},
    {"Controls…", "Commandes…", "Steuerung…", "Comandi…", "Controles…"},
    {"Volume…", "Volume…", "Lautstärke…", "Volume…", "Volumen…"},
    {"Louder", "Plus fort", "Lauter", "Alza il volume", "Subir el volumen"},
    {"Softer", "Moins fort", "Leiser", "Abbassa il volume", "Bajar el volumen"},
    {"Choose another ROM…", "Choisir une autre ROM…", "Andere ROM wählen…", "Scegli un'altra ROM…", "Elegir otra ROM…"},
    {"Folder of the Save", "Dossier de la sauvegarde", "Ordner des Spielstands", "Cartella del salvataggio", "Carpeta de la partida guardada"},
    {"Back to the Launcher…", "Retour au lanceur…", "Zurück zum Launcher…", "Torna al launcher…", "Volver al lanzador…"},
    {"Quit Re:coded", "Quitter Re:coded", "Re:coded beenden", "Esci da Re:coded", "Salir de Re:coded"},
    {"Hide Re:coded", "Masquer Re:coded", "Re:coded ausblenden", "Nascondi Re:coded", "Ocultar Re:coded"},
    {"Diagnosis", "Diagnostic", "Diagnose", "Diagnostica", "Diagnóstico"},

    /* Questions and messages */
    {"Back to the launcher?", "Retourner au lanceur ?", "Zurück zum Launcher?", "Tornare al launcher?", "¿Volver al lanzador?"},
    {"The game stops. What was not saved in the game is lost.",
     "La partie s'arrête. Ce qui n'a pas été sauvegardé dans le jeu est perdu.",
     "Das Spiel wird beendet. Was nicht im Spiel gespeichert wurde, geht verloren.",
     "La partita si interrompe. Ciò che non è stato salvato nel gioco andrà perso.",
     "La partida se detiene. Lo que no se haya guardado en el juego se perderá."},
    {"Back to the launcher", "Retour au lanceur", "Zurück zum Launcher", "Torna al launcher", "Volver al lanzador"},
    {"Go on playing", "Continuer à jouer", "Weiterspielen", "Continua a giocare", "Seguir jugando"},
    {"This is not the right game.", "Ce n'est pas le bon jeu.", "Das ist nicht das richtige Spiel.", "Non è il gioco giusto.",
     "No es el juego correcto."},
    {"This file cannot be read.", "Ce fichier ne peut pas être lu.", "Diese Datei kann nicht gelesen werden.",
     "Impossibile leggere questo file.", "No se puede leer este archivo."},
    {"The European cartridge of Kingdom Hearts Re:coded is needed (code BK9P), as an unpacked .nds file.",
     "Il faut la cartouche européenne de Kingdom Hearts Re:coded (code BK9P), en fichier .nds décompressé.",
     "Benötigt wird das europäische Spielmodul von Kingdom Hearts Re:coded (Code BK9P) als entpackte .nds-Datei.",
     "Serve la scheda di gioco europea di Kingdom Hearts Re:coded (codice BK9P), come file .nds non compresso.",
     "Se necesita el cartucho europeo de Kingdom Hearts Re:coded (código BK9P), como archivo .nds descomprimido."},
    {"Choose another file", "Choisir un autre fichier", "Andere Datei wählen", "Scegli un altro file", "Elegir otro archivo"},
    {"Choose your copy of the game (.nds)", "Choisis ta copie du jeu (.nds)", "Wähle deine Kopie des Spiels (.nds)",
     "Scegli la tua copia del gioco (.nds)", "Elige tu copia del juego (.nds)"},
    {"Cancel", "Annuler", "Abbrechen", "Annulla", "Cancelar"},
    {"The game has stopped.", "Le jeu s'est arrêté.", "Das Spiel wurde unerwartet beendet.", "Il gioco si è interrotto.",
     "El juego se ha detenido."},
    {"What happened is written in this file, to join to a report:\n%s",
     "Ce qui s'est passé est écrit dans ce fichier, à joindre à un signalement :\n%s",
     "Was passiert ist, steht in dieser Datei. Füge sie einer Fehlermeldung bei:\n%s",
     "Quello che è successo è scritto in questo file, da allegare a una segnalazione:\n%s",
     "Lo ocurrido está escrito en este archivo, para adjuntarlo a un informe:\n%s"},
    {"Show the file", "Montrer le fichier", "Datei anzeigen", "Mostra il file", "Mostrar el archivo"},

    /* The controls */
    {"Device", "Périphérique", "Gerät", "Dispositivo", "Dispositivo"},
    {"Keyboard and mouse", "Clavier et souris", "Tastatur und Maus", "Tastiera e mouse", "Teclado y ratón"},
    {"Controller", "Manette", "Controller", "Controller", "Mando"},
    {"Xbox controller", "Manette Xbox", "Xbox-Controller", "Controller Xbox", "Mando de Xbox"},
    {"Mouse buttons", "Boutons de la souris", "Maustasten", "Pulsanti del mouse", "Botones del ratón"},
    {"Sticks", "Sticks", "Sticks", "Levette", "Sticks"},
    {"Left stick", "Stick gauche", "Linker Stick", "Levetta sinistra", "Stick izquierdo"},
    {"Right stick", "Stick droit", "Rechter Stick", "Levetta destra", "Stick derecho"},
    {"Directions", "Directions", "Richtungen", "Direzioni", "Direcciones"},
    {"Pointer", "Curseur", "Zeiger", "Puntatore", "Puntero"},
    {"Buttons", "Touches", "Tasten", "Pulsanti", "Botones"},
    {"Pointer on the lower screen", "Curseur sur l'écran du bas", "Zeiger auf dem unteren Schirm", "Puntatore, schermo inferiore",
     "Puntero, pantalla inferior"},
    {"Touch", "Toucher", "Tippen", "Tocco", "Tocar"},
    {"Up", "Haut", "Oben", "Su", "Arriba"},
    {"Down", "Bas", "Unten", "Giù", "Abajo"},
    {"Left", "Gauche", "Links", "Sinistra", "Izquierda"},
    {"Right", "Droite", "Rechts", "Destra", "Derecha"},
    {"As Delivered", "Touches d'origine", "Zurücksetzen", "Ripristina", "Restablecer"},
    {"Stylus: the mouse's left button, on the lower screen", "Stylet : le clic gauche, sur l'écran du bas",
     "Touchpen: Linksklick auf dem unteren Bildschirm", "Stilo: clic sinistro sullo schermo inferiore",
     "Lápiz táctil: clic izquierdo en la pantalla inferior"},
    {"A DS key given to the mouse is no longer on the keyboard", "Une touche DS mise sur la souris n'est plus utilisable au clavier",
     "Eine DS-Taste auf der Maus liegt nicht mehr auf der Tastatur", "Un tasto DS assegnato al mouse non è più sulla tastiera",
     "Un botón de DS puesto en el ratón deja de estar en el teclado"},
    {"key %d", "touche %d", "Taste %d", "tasto %d", "tecla %d"},
    {"Press a button…", "Appuie sur un bouton…", "Drücke eine Taste…", "Premi un pulsante…", "Pulsa un botón…"},
    {"Click or wheel…", "Clique ou tourne la molette…", "Klicke oder drehe das Rad…", "Clicca o gira la rotella…", "Haz clic o gira la rueda…"},
    {"Press a key or click…", "Appuie sur une touche ou clique…", "Drücke eine Taste oder klicke…", "Premi un tasto o clicca…",
     "Pulsa una tecla o haz clic…"},
    {"Click a box, then press the key you want, or click, or turn the wheel.",
     "Clique sur une case, puis appuie sur la touche voulue, ou clique, ou tourne la molette.",
     "Klicke auf ein Feld und drücke dann die gewünschte Taste, klicke oder drehe das Rad.",
     "Clicca su una casella, poi premi il tasto che vuoi, clicca o gira la rotella.",
     "Haz clic en una casilla y pulsa la tecla que quieras, haz clic o gira la rueda."},
    {"Click a box, then press a button of the controller.", "Clique sur une case, puis appuie sur un bouton de la manette.",
     "Klicke auf ein Feld und drücke dann eine Taste des Controllers.", "Clicca su una casella, poi premi un pulsante del controller.",
     "Haz clic en una casilla y pulsa un botón del mando."},
    {"\nOnly the device chosen above plays: not the controller now.",
     "\nSeul le périphérique choisi en haut joue : pas la manette pour l'instant.",
     "\nNur das oben gewählte Gerät spielt: der Controller zurzeit nicht.",
     "\nGioca solo il dispositivo scelto in alto: ora non il controller.",
     "\nSolo juega el dispositivo elegido arriba: ahora el mando no."},
    {"\nOnly the device chosen above plays: not the keyboard and mouse now.",
     "\nSeul le périphérique choisi en haut joue : pas le clavier ni la souris pour l'instant.",
     "\nNur das oben gewählte Gerät spielt: Tastatur und Maus zurzeit nicht.",
     "\nGioca solo il dispositivo scelto in alto: ora non la tastiera e il mouse.",
     "\nSolo juega el dispositivo elegido arriba: ahora el teclado y el ratón no."},
    {"A button or a direction of the cross; of a stick when it is set to \"Buttons\".\nEscape: leave it as it is.",
     "Un bouton ou une direction de la croix ; d'un stick s'il est réglé sur « Touches ».\nÉchap : ne rien changer.",
     "Eine Taste oder eine Richtung des Steuerkreuzes; eines Sticks, wenn er auf „Tasten“ steht.\nEsc: nichts ändern.",
     "Un pulsante o una direzione della croce; di una levetta se è impostata su «Pulsanti».\nEsc: non cambiare nulla.",
     "Un botón o una dirección de la cruceta; de un stick si está en «Botones».\nEsc: no cambiar nada."},
    {"This one is on the mouse, no longer on the keyboard: right click, wheel click or the wheel.\nEscape: leave it as it is.",
     "Celle-ci est sur la souris, plus au clavier : clic droit, clic molette ou molette.\nÉchap : ne rien changer.",
     "Diese liegt auf der Maus, nicht mehr auf der Tastatur: Rechtsklick, Radklick oder Rad.\nEsc: nichts ändern.",
     "Questo è sul mouse, non più sulla tastiera: clic destro, clic rotella o rotella.\nEsc: non cambiare nulla.",
     "Este está en el ratón, ya no en el teclado: clic derecho, clic de rueda o rueda.\nEsc: no cambiar nada."},
    {"A key, right click, wheel click or the wheel. A click is added to the key.\nEscape: leave it as it is.",
     "Une touche, clic droit, clic molette ou molette. Un clic s'ajoute à la touche.\nÉchap : ne rien changer.",
     "Eine Taste, Rechtsklick, Radklick oder Rad. Ein Klick kommt zur Taste hinzu.\nEsc: nichts ändern.",
     "Un tasto, clic destro, clic rotella o rotella. Un clic si aggiunge al tasto.\nEsc: non cambiare nulla.",
     "Una tecla, clic derecho, clic de rueda o rueda. Un clic se añade a la tecla.\nEsc: no cambiar nada."},

    /* The mouse and the controllers */
    {"Right click", "Clic droit", "Rechtsklick", "Clic destro", "Clic derecho"},
    {"Wheel click", "Clic molette", "Radklick", "Clic rotella", "Clic de rueda"},
    {"Wheel up", "Molette haut", "Rad hoch", "Rotella su", "Rueda arriba"},
    {"Wheel down", "Molette bas", "Rad runter", "Rotella giù", "Rueda abajo"},
    {"Button 4", "Bouton 4", "Taste 4", "Pulsante 4", "Botón 4"},
    {"Button 5", "Bouton 5", "Taste 5", "Pulsante 5", "Botón 5"},
    {"Bottom button", "Bouton du bas", "Untere Taste", "Pulsante in basso", "Botón inferior"},
    {"Right button", "Bouton de droite", "Rechte Taste", "Pulsante a destra", "Botón derecho"},
    {"Left button", "Bouton de gauche", "Linke Taste", "Pulsante a sinistra", "Botón izquierdo"},
    {"Top button", "Bouton du haut", "Obere Taste", "Pulsante in alto", "Botón superior"},
    {"Left stick, pressed", "Stick gauche enfoncé", "Linker Stick, gedrückt", "Levetta sinistra premuta", "Stick izquierdo pulsado"},
    {"Right stick, pressed", "Stick droit enfoncé", "Rechter Stick, gedrückt", "Levetta destra premuta", "Stick derecho pulsado"},
    {"Left stick ↑", "Stick gauche ↑", "Linker Stick ↑", "Levetta sinistra ↑", "Stick izquierdo ↑"},
    {"Left stick ↓", "Stick gauche ↓", "Linker Stick ↓", "Levetta sinistra ↓", "Stick izquierdo ↓"},
    {"Left stick ←", "Stick gauche ←", "Linker Stick ←", "Levetta sinistra ←", "Stick izquierdo ←"},
    {"Left stick →", "Stick gauche →", "Linker Stick →", "Levetta sinistra →", "Stick izquierdo →"},
    {"Right stick ↑", "Stick droit ↑", "Rechter Stick ↑", "Levetta destra ↑", "Stick derecho ↑"},
    {"Right stick ↓", "Stick droit ↓", "Rechter Stick ↓", "Levetta destra ↓", "Stick derecho ↓"},
    {"Right stick ←", "Stick droit ←", "Rechter Stick ←", "Levetta destra ←", "Stick derecho ←"},
    {"Right stick →", "Stick droit →", "Rechter Stick →", "Levetta destra →", "Stick derecho →"},
    {"Cross ↑", "Croix ↑", "Steuerkreuz ↑", "Croce ↑", "Cruceta ↑"},
    {"Cross ↓", "Croix ↓", "Steuerkreuz ↓", "Croce ↓", "Cruceta ↓"},
    {"Cross ←", "Croix ←", "Steuerkreuz ←", "Croce ←", "Cruceta ←"},
    {"Cross →", "Croix →", "Steuerkreuz →", "Croce →", "Cruceta →"},

    /* The keyboard */
    {"Return", "Entrée", "Eingabe", "Invio", "Intro"},
    {"Enter (keypad)", "Entrée (pavé)", "Enter (Ziffernblock)", "Invio (tastierino)", "Intro (teclado num.)"},
    {"%s (keypad)", "%s (pavé)", "%s (Ziffernblock)", "%s (tastierino)", "%s (teclado num.)"},
    {"Tab", "Tabulation", "Tab", "Tab", "Tabulador"},
    {"Space", "Espace", "Leertaste", "Spazio", "Espacio"},
    {"Backspace", "Retour arrière", "Rücktaste", "Backspace", "Retroceso"},
    {"Delete", "Suppr.", "Entf", "Canc", "Supr"},
    {"Insert", "Inser.", "Einfg", "Ins", "Insert"},
    {"Left Shift", "Maj. gauche", "Umschalt links", "Maiusc sinistro", "Mayús izquierda"},
    {"Right Shift", "Maj. droite", "Umschalt rechts", "Maiusc destro", "Mayús derecha"},
    {"Left Control", "Contrôle gauche", "Control links", "Control sinistro", "Control izquierdo"},
    {"Right Control", "Contrôle droite", "Control rechts", "Control destro", "Control derecho"},
    {"Left Ctrl", "Ctrl gauche", "Strg links", "Ctrl sinistro", "Ctrl izquierdo"},
    {"Right Ctrl", "Ctrl droite", "Strg rechts", "Ctrl destro", "Ctrl derecho"},
    {"Left Option", "Option gauche", "Option links", "Opzione sinistro", "Opción izquierda"},
    {"Right Option", "Option droite", "Option rechts", "Opzione destro", "Opción derecha"},
    {"Home", "Début", "Pos1", "Inizio", "Inicio"},
    {"End", "Fin", "Ende", "Fine", "Fin"},
    {"Page Up", "Page préc.", "Bild auf", "Pag su", "Re Pág"},
    {"Page Down", "Page suiv.", "Bild ab", "Pag giù", "Av Pág"},
};
enum { WORDS = sizeof words / sizeof words[0] };

int language_of(const char *code)
{
    for (int i = ENGLISH; i <= LANGUAGES; i++)
        if (!strncmp(code, language_codes[i], 2))
            return i;
    return 0;
}

const char *say(const char *english)
{
    for (int i = 0; language != ENGLISH && i < WORDS; i++)
        if (!strcmp(words[i][0], english))
            return words[i][language - 1];
    return english;
}

const char *unsay(const char *text)
{
    for (int i = 0; i < WORDS; i++)
        for (int k = 0; k < LANGUAGES; k++)
            if (!strcmp(words[i][k], text))
                return words[i][0];
    return text;
}
