# Serveur de la borne : pad (boutons + micro) -> jeu.py tourne ici -> images vers la matrice.
# Maintenir le bouton PARLER du pad = parler : la phrase est transcrite (Mistral Voxtral),
# l'IA réécrit jeu.py, le jeu redémarre. « annule » revient à la version d'avant.
# La matrice dessine elle-même (calque) l'animation pendant qu'on parle, puis la phrase entendue (qui défile en entier) et le retour de l'IA ;
# pendant que l'IA travaille on continue de jouer (pastille en haut à droite) ; le serveur envoie des ordres.
# Env : MISTRAL_API_KEY (obligatoire), TOKEN (conseillé), PORT, DEBUG=1 (affiche aussi le code de l'IA et les boutons),
#       MATRICE_SERIE (port USB de la matrice, voir lancer-serveur ; la matrice en WiFi continue de marcher en plus), MATRICE_BAUD.
# Lancer : python server.py
import ast, asyncio, difflib, io, os, re, shutil, sys, time, unicodedata, wave
from array import array
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
import aiohttp
from aiohttp import web
from encodeur import encoder
from overlay import Calque

VERSION = "2026-12-23b" # à changer à chaque modif : affichée au démarrage pour vérifier que la mise à jour est bien celle qui tourne
print("=== serveur borne voix, version %s (images : octet de type + données ; calque vocal dessiné par la matrice) ===" % VERSION, flush=True)

ICI = Path(__file__).parent
JEU, VERS = ICI / "jeu.py", ICI / "versions"
RATE, W, H = 16000, 64, 64
FRAME = W * H * 2
TOKEN = os.environ.get("TOKEN", "")
CLE = os.environ["MISTRAL_API_KEY"]
MODELE_IA = "mistral-5-flash"
DEBUG = os.environ.get("DEBUG") == "1"
SERIE = os.environ.get("MATRICE_SERIE", "")             # matrice branchée en USB : COM25, /dev/ttyACM0 ou "auto" ; vide = matrice en WiFi
BAUD = int(os.environ.get("MATRICE_BAUD", 2000000))
OK_IMPORT = {"math", "random", "time"}

ERRS = (Path(__file__).parent / "runner.err", Path(__file__).parent / "runner2.err")   # stderr du jeu en cours / du candidat (alternés)
etat = {"err": None, "proc": None, "pump": None, "btn": 0, "ptt": False, "audio": bytearray(), "derniere": None, "brute": None, "t_ptt": 0.0, "seq_img": 0, "seq_cal": 0}
# compteurs du moniteur (remis à zéro toutes les 5 s) : pad = messages reçus, changements de boutons, écart max entre deux messages ;
# jeu = images reçues, écart max entre deux images, temps d'encodage max ; derniere_* = horodatages pour mesurer les écarts
st = {"pad_msg": 0, "pad_chg": 0, "pad_ecart": 0.0, "img": 0, "ident": 0, "img_ecart": 0.0, "enc": 0.0, "t_pad": 0.0, "t_img": 0.0, "t_envoi": 0.0}
matrices = {}   # websocket -> événement « nouvelle image disponible »
calque = Calque()


def reveiller():
    """Prévient les matrices qu'il y a du nouveau (image ou ordre du calque)."""
    for evt in matrices.values():
        evt.set()


def calque_change():
    etat["seq_cal"] += 1
    reveiller()


calque.change = calque_change
verrou = None   # créé au démarrage (dépend de la boucle asyncio)
# Compression des images dans un autre processus seulement s'il y a un autre cœur (Pi Zero = 1 cœur : ça n'aurait que des coûts)
encodage = ProcessPoolExecutor(1) if (os.cpu_count() or 1) > 1 else None


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


JOURNAL_IA = ICI / "ia.log"   # tout l'échange avec l'IA (phrase, demande, réponse complète, verdict), à garder pour comprendre ce qu'elle a fait


def journal_ia(titre, corps=""):
    try:
        if JOURNAL_IA.exists() and JOURNAL_IA.stat().st_size > 2_000_000:   # ponytail: une seule archive, la précédente est écrasée
            JOURNAL_IA.replace(ICI / "ia.log.old")
        with open(JOURNAL_IA, "a", encoding="utf-8") as f:
            f.write("[%s] %s\n%s%s" % (time.strftime("%Y-%m-%d %H:%M:%S"), titre, corps.rstrip(), "\n\n" if corps else ""))
    except OSError as e:
        print("journal ia :", e, flush=True)


SYSTEME = """Tu écris des jeux Python pour une matrice de LED 64x64 pilotée par un joystick 4 directions et 2 boutons.
Réponds par UNE phrase de résumé de ce que tu as changé (français, 90 caractères maximum, sans accents), puis le fichier jeu.py complet dans un bloc ```python, rien d'autre.
Interface imposée (ne la change jamais) :
  def setup():            # (ré)initialise l'état du jeu
  def update(btn, dt):    # btn = entier de bits ; dt en secondes. Constantes DÉJÀ définies (ne les redéfinis pas) :
                          # GAUCHE, DROITE, HAUT, BAS (joystick), A, B (boutons). Test : if btn & GAUCHE:
  def draw(fb):           # dessine l'image
fb : fb.clear((r,g,b)), fb.pixel(x,y,(r,g,b)), fb.rect(x,y,w,h,(r,g,b)). Écran 64x64, (0,0) en haut à gauche, couleurs 0-255.
Règles : imports autorisés = math, random, time seulement ; pas de print, pas de fichier, pas de réseau, pas de boucle infinie ;
update+draw doivent rester rapides (< 30 ms) ; pas de texte à l'écran (dessine des formes).
Modification : change seulement ce qui est demandé et garde tout le reste du jeu tel quel."""

# Mode « phrase » : la phrase dite s'affiche en toutes lettres dans un décor animé inspiré de son sens (nouveau fichier à chaque phrase).
SYSTEME_PHRASE = """Tu écris une petite animation Python pour une matrice de LED 64x64.
Elle affiche EN ENTIER, en toutes lettres et bien lisible, la phrase que l'utilisateur vient de dire, dans un décor animé
qui s'inspire de ce qu'elle raconte (couleurs, formes, mouvement, ambiance). Exemple : « il neige sur la montagne » =
flocons qui tombent sur des sommets blancs, ciel bleu nuit, texte blanc.
Réponds par UNE phrase décrivant le thème choisi (français, 90 caractères maximum, sans accents), puis le fichier jeu.py complet dans un bloc ```python, rien d'autre.
Interface imposée :
  def setup():            # initialise l'animation
  def update(btn, dt):    # dt en secondes (btn = boutons, tu peux l'ignorer)
  def draw(fb):           # dessine l'image
fb : fb.clear((r,g,b)), fb.pixel(x,y,(r,g,b)), fb.rect(x,y,w,h,(r,g,b)),
     fb.phrase(PHRASE, couleur_texte, couleur_bandeau, y=None) : écrit toute la phrase (coupe les lignes, centre, grossit
     si elle est courte, fait défiler si elle est longue, bandeau derrière les lettres). y = haut du bloc de texte
     (None = centré ; choisis y pour laisser voir le principal du décor, ex. y=2 en haut ou y=44 en bas pour une phrase courte).
     Écran 64x64, (0,0) en haut à gauche, couleurs 0-255.
Texte : PHRASE = la phrase mot pour mot (constante en haut du fichier) ; appelle fb.phrase UNE fois, EN DERNIER dans draw ;
ne dessine pas de texte toi-même. Couleur du texte très claire, bandeau sombre (ou l'inverse), assortis au thème.
Décor : tout ton travail est là. Riche et reconnaissable (plusieurs éléments du thème, animés), occupe tout l'écran.
Règles : imports autorisés = math, random, time seulement ; pas de classe (dictionnaires et listes) ; pas de print, pas de fichier,
pas de réseau, pas de boucle infinie.
Vitesse (TRÈS important : petit Raspberry à 1 cœur, 20 images/s) : tout ce qui ne bouge pas (ciel, dégradé, sol, bâtiments, lignes) est
dessiné UNE seule fois puis recopié. Fais exactement ainsi, avec FOND = None mis dans setup() :
  def draw(fb):
      global FOND
      if FOND is None:
          ...            # décor fixe, aussi détaillé que tu veux
          FOND = bytes(fb.buf)
      fb.buf[:] = FOND
      ...                # seulement ce qui bouge : 80 appels fb.pixel/fb.rect au maximum par image, boucles comprises
      fb.phrase(...)
Pour les éléments mobiles, préfère quelques fb.rect à des lignes ou des cercles tracés pixel par pixel."""


def mode():
    """« jeu » (l'IA modifie le jeu) ou « phrase » (la phrase s'affiche dans un décor) ; mode.txt, changé à la voix : « mode phrase » / « mode jeu »."""
    try:
        return (ICI / "mode.txt").read_text().strip() or "jeu"
    except OSError:
        return "jeu"


# ---------- consommation de jetons : une ligne par requête dans tokens.csv (date, étape, modèle, jetons entrée/sortie/total, secondes d'audio) ----------
JETONS = ICI / "tokens.csv"


def jetons(etape, modele, u):
    u = u if isinstance(u, dict) else {}
    ligne = (time.strftime("%Y-%m-%d %H:%M:%S"), etape, modele, u.get("prompt_tokens", ""), u.get("completion_tokens", ""),
             u.get("total_tokens", ""), u.get("prompt_audio_seconds", ""))
    try:
        if not JETONS.exists():
            JETONS.write_text("date,etape,modele,jetons_entree,jetons_sortie,jetons_total,audio_s" + chr(10))
        with JETONS.open("a") as f:
            f.write(",".join(map(str, ligne)) + chr(10))
    except OSError:
        pass
    log("JETONS %s : entrée %s, sortie %s, total %s" % (etape, ligne[3] or "?", ligne[4] or "?", ligne[5] or "?"))


# ---------- voix -> texte ----------
async def transcrire(pcm, s):
    wav = io.BytesIO()
    with wave.open(wav, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm)
    f = aiohttp.FormData()
    f.add_field("file", wav.getvalue(), filename="phrase.wav", content_type="audio/wav")
    f.add_field("model", "voxtral-mini-latest")
    f.add_field("language", "fr")
    t0 = time.time()
    async with s.post("https://api.mistral.ai/v1/audio/transcriptions", data=f,
                      headers={"Authorization": "Bearer " + CLE}) as r:
        if r.status != 200:
            log("STT ERREUR", r.status, (await r.text())[:200])
            return ""
        j = await r.json()
        texte = j.get("text", "").strip()
    jetons("STT", "voxtral-mini-latest", j.get("usage"))
    log("STT (%.1f s)" % (time.time() - t0))
    return texte


# ---------- texte -> code ----------
async def ia(s, code, demande, erreur):
    phrase = mode() == "phrase"
    msg = ("Phrase : %s" % demande) if phrase else "Jeu actuel :\n```python\n%s\n```\nDemande : %s" % (code, demande)
    if erreur:
        msg += "\nTa version précédente a échoué :\n%s\nCorrige." % erreur
    t0 = time.time()
    journal_ia("DEMANDE A L'IA (jeu de %d lignes envoyé avec)" % code.count("\n"),
               "demande : %s%s" % (demande, ("\nerreur de la version précédente : " + erreur) if erreur else ""))
    async with s.post("https://api.mistral.ai/v1/chat/completions",
                      headers={"Authorization": "Bearer " + CLE},
                      json={"model": MODELE_IA, "reasoning_effort": "low",   # Mistral 5 refuse temperature
                            "messages": [{"role": "system", "content": SYSTEME_PHRASE if phrase else SYSTEME},
                                         {"role": "user", "content": msg}]}) as r:
        j = await r.json()
    jetons("IA", MODELE_IA, j.get("usage"))
    try:
        c = j["choices"][0]["message"]["content"]
    except (KeyError, IndexError):
        log("IA ERREUR :", str(j)[:300])
        journal_ia("ERREUR DE L'API IA (%.1f s)" % (time.time() - t0), str(j)[:1000])
        return "", None
    if isinstance(c, list):   # certains modèles renvoient une liste de morceaux
        c = "".join(p.get("text", "") for p in c if isinstance(p, dict))
    m = re.search(r"```(?:python)?\n(.*?)```", c, re.S)
    code = m.group(1) if m else None
    resume = " ".join(c[:m.start()].split())[:120] if m else ""    # la phrase avant le bloc de code : ce que l'IA dit avoir fait
    log("IA (%.1f s) : %s" % (time.time() - t0, "%d lignes de code" % code.count("\n") if code else "pas de bloc de code"))
    journal_ia("REPONSE DE L'IA (%.1f s)" % (time.time() - t0), c)
    if DEBUG:
        log("--- réponse de l'IA ---\n" + c + "\n--- fin ---")
    return resume, code


def verifier(code):
    # ponytail: filtre par AST, pas un vrai bac à sable ; conteneur/utilisateur dédié si la borne devient publique
    try:
        arbre = ast.parse(code)
    except SyntaxError as e:
        return "syntaxe : %s" % e
    for n in ast.walk(arbre):
        if isinstance(n, (ast.Import, ast.ImportFrom)):
            noms = [a.name for a in n.names] if isinstance(n, ast.Import) else [n.module or ""]
            if any(x.split(".")[0] not in OK_IMPORT for x in noms):
                return "import interdit (seulement math, random, time)"
        if isinstance(n, ast.Name) and n.id in ("open", "exec", "eval", "compile", "__import__", "input"):
            return "fonction interdite : " + n.id
        if isinstance(n, ast.Attribute) and n.attr.startswith("__"):
            return "attribut interdit : " + n.attr
    return None


# ---------- processus du jeu ----------
async def arreter():
    if etat["pump"]:
        etat["pump"].cancel()
    p = etat["proc"]
    if p and p.returncode is None:
        p.kill()
        await p.wait()
    etat["proc"] = etat["pump"] = None


def envoyer_btn():
    p = etat["proc"]
    if p and p.returncode is None:
        try:
            p.stdin.write(b"%d\n" % (etat["btn"] & 63))
        except Exception:
            pass


async def pompe(p):
    loop = asyncio.get_running_loop()
    try:
        while True:
            f = await p.stdout.readexactly(FRAME)
            t = time.time()
            if st["t_img"]:
                st["img_ecart"] = max(st["img_ecart"], t - st["t_img"])
            st["t_img"] = t
            st["img"] += 1
            if f == etat["brute"]:                # image identique à la précédente (Tetris : la plupart du temps) : rien à encoder ni à envoyer
                if t - st["t_envoi"] < 1.0:       # (on la renvoie quand même toutes les secondes : preuve de vie pour la matrice)
                    st["ident"] += 1
                else:
                    st["t_envoi"] = t
                    etat["seq_img"] += 1
                    reveiller()
                continue
            etat["brute"], st["t_envoi"] = f, t
            if encodage:                          # autre cœur dispo : la boucle du serveur (pad, WebSocket) n'est pas bloquée
                try:
                    etat["derniere"] = await loop.run_in_executor(encodage, encoder, f)
                except Exception as e:            # processus d'encodage mort : on encode ici plutôt que de couper le jeu
                    log("encodage en processus séparé HS (%r), repli sur le serveur" % e)
                    etat["derniere"] = encoder(f)
            else:
                etat["derniere"] = encoder(f)
            st["enc"] = max(st["enc"], time.time() - t)
            etat["seq_img"] += 1
            reveiller()                       # chaque matrice envoie la dernière image dès qu'elle est prête
    except asyncio.IncompleteReadError:
        log("le jeu s'est arrêté :", (etat["err"] or ERRS[0]).read_text(errors="replace")[-300:])


async def lancer(chemin):
    """Démarre chemin ; None si 10 images de suite sortent sans plantage, sinon le message d'erreur.
    Le jeu en cours continue de tourner (on peut y jouer) jusqu'à ce que le nouveau soit validé : alors seulement il le remplace."""
    err_f = ERRS[1] if etat["err"] == ERRS[0] else ERRS[0]      # deux fichiers d'erreurs en alternance : le jeu en cours garde le sien
    env = {k: v for k, v in os.environ.items() if k not in ("MISTRAL_API_KEY", "TOKEN")}  # le jeu ne voit pas la clé
    with open(err_f, "wb") as err:
        p = await asyncio.create_subprocess_exec(
            sys.executable, str(ICI / "runner.py"), str(chemin),
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=err, env=env)

    async def dix():
        for _ in range(10):
            await p.stdout.readexactly(FRAME)
    try:
        await asyncio.wait_for(dix(), 5)
    except Exception:
        p.kill()
        return err_f.read_text(errors="replace")[-500:] or "aucune image en 5 s"
    await arreter()                                             # nouveau jeu validé : il prend la place de l'ancien
    etat["err"] = err_f
    etat["proc"] = p
    etat["pump"] = asyncio.create_task(pompe(p))
    envoyer_btn()
    return None


def sauver_version():
    n = len(list(VERS.glob("jeu-*.py")))
    shutil.copy(JEU, VERS / ("jeu-%03d.py" % n))
    return n


# ---------- jeux nommés (jeux/<nom>.py sur le Pi) : « sauvegarde snake », « charge snake », « liste des jeux » ----------
JEUX = ICI / "jeux"


def nettoyer(t):
    """Texte parlé -> minuscules sans accents ni ponctuation."""
    t = "".join(c for c in unicodedata.normalize("NFD", t) if not unicodedata.combining(c)).lower()
    return " ".join(re.sub(r"[^a-z0-9 ]", " ", t).split())


def nom_jeu(t):
    return "-".join(nettoyer(t).split())[:30]


def ordre_jeux(texte):
    """Reconnaît un ordre de gestion des jeux : (action, nom) ou None si c'est une demande pour l'IA."""
    t = nettoyer(texte)
    if re.match(r"^(liste|quels|montre|affiche) .*jeux|^(liste|jeux)$", t):
        return "liste", ""
    m = re.match(r"^(?:sauvegarde|sauve|enregistre)(?: le jeu| ce jeu)?(?: sous le nom| sous| comme| nomme| appele)? (.+)$", t)
    if m:
        return "sauve", nom_jeu(m.group(1))
    m = re.match(r"^(?:charge|ouvre|lance|reprends|recharge)(?: le jeu| mon jeu| le)? (.+)$", t)
    if m:
        return "charge", nom_jeu(m.group(1))
    return None


def noms_jeux():
    return sorted(f.stem for f in JEUX.glob("*.py"))


async def commande(texte):
    """Applique l'ordre vocal ; renvoie (statut, résumé) : statut = "OK", "ECHEC" ou "ANNULE" (affiché sur la matrice),
    résumé = ce que l'IA dit avoir fait (ou pourquoi ça a échoué). Le jeu en cours reste jouable pendant tout le travail de l'IA."""
    async with verrou:
        if texte.lower().strip(" .!").startswith("annule"):
            vs = sorted(VERS.glob("jeu-*.py"))
            if len(vs) < 2:
                log("rien à annuler")
                return "RIEN A ANNULER", ""
            vs[-1].unlink()
            shutil.copy(vs[-2], JEU)
            await lancer(JEU)
            log("annulé -> retour à " + vs[-2].name)
            journal_ia("ANNULE -> retour à " + vs[-2].name)
            return "ANNULE", "RETOUR A LA VERSION D'AVANT"
        m = re.match(r"^mode (jeu|phrase)s?$", nettoyer(texte))
        if m:
            (ICI / "mode.txt").write_text(m.group(1))
            log("mode :", m.group(1))
            return "OK", "MODE PHRASE : DIS UNE PHRASE" if m.group(1) == "phrase" else "MODE JEU"
        ordre = ordre_jeux(texte)
        if ordre:
            action, nom = ordre
            JEUX.mkdir(exist_ok=True)
            if action == "liste":
                noms = noms_jeux()
                log("jeux :", ", ".join(noms) or "aucun")
                return "OK", ("JEUX : " + ", ".join(noms)) if noms else "AUCUN JEU SAUVEGARDE"
            if action == "sauve" and nom:
                shutil.copy(JEU, JEUX / (nom + ".py"))
                log("jeu sauvegardé -> jeux/%s.py" % nom)
                return "OK", "JEU SAUVEGARDE : " + nom.replace("-", " ")
            if action == "charge":
                trouve = difflib.get_close_matches(nom, noms_jeux(), 1, 0.6)
                if trouve:
                    shutil.copy(JEUX / (trouve[0] + ".py"), JEU)
                    erreur = await lancer(JEU)
                    if erreur:
                        log("jeu chargé mais plante :", erreur[:300])
                        return "ECHEC", "CE JEU PLANTE"
                    sauver_version()
                    log("jeu chargé <- jeux/%s.py" % trouve[0])
                    return "OK", "JEU CHARGE : " + trouve[0].replace("-", " ")
                # aucun jeu de ce nom : c'est peut-être une demande pour l'IA (« lance une balle »), on continue
        base, erreur, essai = JEU.read_text(encoding="utf-8"), "", ICI / "essai.py"
        async with aiohttp.ClientSession() as s:
            for tentative in (1, 2):
                log("IA, tentative %d/2..." % tentative)
                resume, code = await ia(s, base, texte, erreur)
                erreur = verifier(code) if code else "pas de code dans la réponse"
                if erreur:
                    log("code refusé :", erreur[:300])
                    journal_ia("CODE REFUSE (tentative %d)" % tentative, erreur[:500])
                else:
                    essai.write_text(code, encoding="utf-8")
                    erreur = await lancer(essai)
                    if erreur:
                        log("le jeu plante au démarrage :", erreur[:300])
                        journal_ia("LE JEU PLANTE AU DEMARRAGE (tentative %d)" % tentative, erreur[:500])
                if not erreur:
                    shutil.copy(essai, JEU)
                    n = sauver_version()
                    log("jeu modifié -> versions/jeu-%03d.py" % n)
                    journal_ia("OK : jeu modifié -> versions/jeu-%03d.py (tentative %d)" % (n, tentative), "résumé affiché : " + resume)
                    return "OK", resume
        if not etat["proc"] or etat["proc"].returncode is not None:
            await lancer(JEU)   # le jeu en cours est mort entre-temps : on relance la dernière version qui marche
        log("abandon : version précédente conservée")
        journal_ia("ECHEC : version précédente conservée", erreur[:500])
        return "ECHEC", "L'IA N'A PAS REUSSI : " + erreur.strip().splitlines()[-1][:60] if erreur.strip() else "L'IA N'A PAS REUSSI"


async def traiter(pcm):
    debut = time.monotonic()
    calque.travail(1)                       # pastille « l'IA travaille » en haut à droite jusqu'à la fin
    try:
        async with aiohttp.ClientSession() as s:
            texte = await transcrire(pcm, s)
        if not texte:
            log("rien compris")
            calque.resultat("RIEN ENTENDU", 2.5)
            return
        log("« %s »" % texte)
        journal_ia("PHRASE ENTENDUE", texte)
        calque.texte(texte)               # la phrase défile en entier ; le jeu est jouable, l'IA travaille déjà
        statut, resume = await commande(texte)
        calque.resultat(statut, 3.5, time.monotonic() - debut, resume)
    except Exception as e:   # une panne réseau ne doit pas laisser le jeu à l'arrêt
        log("erreur commande :", repr(e))
        journal_ia("ERREUR (panne réseau ou serveur)", repr(e))
        calque.resultat("ECHEC", 3.5, None, "PANNE RESEAU OU SERVEUR")
        if not etat["proc"] or etat["proc"].returncode is not None:
            await lancer(JEU)
    finally:
        calque.travail(-1)


# ---------- enregistrement des phrases (pour réécouter / déboguer le micro) ----------
AUDIO = ICI / "audio"


def sauver_audio(pcm):
    AUDIO.mkdir(exist_ok=True)
    f = AUDIO / time.strftime("phrase-%H%M%S.wav")
    with wave.open(str(f), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm)
    for vieux in sorted(AUDIO.glob("phrase-*.wav"), key=lambda p: p.stat().st_mtime)[:-10]:   # on garde les 10 dernières
        vieux.unlink()
    x = array("h", pcm)
    pic = max(abs(v) for v in x)
    rms = int((sum(v * v for v in x) / len(x)) ** 0.5)
    log("audio enregistré : audio/%s  (volume moyen %d, pic %d sur 32767)" % (f.name, rms, pic))
    if pic < 500:
        log("ATTENTION : micro quasi muet -> vérifie le câblage (SD, SCK, WS, L/R) ou monte GAIN_MICRO")


async def dernier_wav(req):
    if refuse(req):
        return web.Response(status=401)
    fichiers = sorted(AUDIO.glob("phrase-*.wav"), key=lambda p: p.stat().st_mtime) if AUDIO.exists() else []
    return web.FileResponse(fichiers[-1]) if fichiers else web.Response(status=404, text="aucune phrase")


# ---------- WebSockets ----------
def refuse(req):
    if TOKEN and req.query.get("k") != TOKEN:
        log("connexion REFUSÉE (mauvais token) :", req.path, "depuis", req.remote)
        return True
    return False


async def ws_pad(req):
    if refuse(req):
        return web.Response(status=401)
    ws = web.WebSocketResponse(heartbeat=20, protocols=("arduino",))   # protocole annoncé par les ESP32
    await ws.prepare(req)
    log("pad connecté (%s)" % req.remote)
    t_connexion = time.time()
    st["t_pad"] = 0.0
    async for msg in ws:
        d = msg.data if msg.type == aiohttp.WSMsgType.BINARY else b""
        if len(d) < 2:
            continue
        if d[0] == 3:                           # [3, texte] : le moniteur du pad (WiFi, boucle, mémoire)
            log("pad :", d[1:].decode(errors="replace"))
            continue
        if d[0] == 1:                           # [1, boutons]  bit6 = parler
            t = time.time()
            if st["t_pad"]:
                ecart = t - st["t_pad"]
                st["pad_ecart"] = max(st["pad_ecart"], ecart)
                if ecart > 1.0:                 # le pad envoie au moins toutes les 500 ms : au-delà, le WiFi ou le pad a calé
                    log("PAD SILENCIEUX pendant %.1f s (le pad envoie au moins toutes les 0,5 s)" % ecart)
            st["t_pad"] = t
            st["pad_msg"] += 1
            if (d[1] & 127) != (etat["btn"] | (64 if etat["ptt"] else 0)):
                st["pad_chg"] += 1
            ptt = bool(d[1] & 64)
            if DEBUG and (d[1] & 63) != etat["btn"]:
                log("boutons : " + bin(d[1] & 63)[2:].zfill(6))
            if ptt and not etat["ptt"]:
                etat["audio"].clear()
                etat["t_ptt"] = time.time()
                calque.parle()
                log("PARLER : début")
            if etat["ptt"] and not ptt:
                duree = len(etat["audio"]) / 2 / RATE
                log("PARLER : fin (%.1f s d'audio)" % duree)
                if duree > 0.4:
                    pcm = bytes(etat["audio"])
                    sauver_audio(pcm)
                    calque.attente()
                    asyncio.create_task(traiter(pcm))
                else:
                    calque.resultat("TROP COURT", 1.5)
            if d[1] & 63:
                calque.demarrer()                   # premier appui : la matrice quitte l'animation de connexion
            etat["ptt"], etat["btn"] = ptt, d[1] & 63
            envoyer_btn()
        elif d[0] == 2 and etat["ptt"] and len(etat["audio"]) < RATE * 2 * 30:   # [2, PCM 16 bits]
            pcm = d[1:][: (len(d) - 1) // 2 * 2]
            etat["audio"] += pcm
            x = array("h", pcm)
            if x:
                calque.entend((sum(v * v for v in x) / len(x)) ** 0.5)   # volume -> animation
    log("pad déconnecté après %.0f s (code %s, erreur %s)" % (time.time() - t_connexion, ws.close_code, ws.exception()))
    return ws


def etat_pi():
    """Santé du Raspberry Pi (Linux seulement) : charge CPU, température, fréquence, bridage. Un Pi qui chauffe ou qui manque
    de tension (bridage) ralentit tout après quelques minutes : c'est ici qu'on le voit."""
    def lire(chemin, div=1.0):
        try:
            return float(Path(chemin).read_text().split()[0]) / div
        except (OSError, ValueError, IndexError):
            return None
    r = ["PI"]
    if hasattr(os, "getloadavg"):
        r.append("charge %.2f %.2f %.2f (%d cœurs)" % (*os.getloadavg(), os.cpu_count() or 0))
    t = lire("/sys/class/thermal/thermal_zone0/temp", 1000)
    if t is not None:
        r.append("%.0f °C" % t)
    f = lire("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", 1000)
    if f is not None:
        r.append("%.0f MHz" % f)
    for ch in ("/sys/devices/platform/soc/soc:firmware/get_throttled", "/sys/devices/platform/soc/soc:firmware/raspberrypi-hwmon/hwmon/hwmon1/in0_lcrit_alarm"):
        try:                                    # bit 0 = sous-tension en ce moment, 16 = sous-tension déjà vue, 1/17 = fréquence bridée, 2/18 = bridage, 3/19 = limite thermique
            r.append("bridage 0x%x" % int(Path(ch).read_text().strip(), 0))
            break
        except (OSError, ValueError):
            pass
    return " | ".join(r)


async def moniteur():
    """Toutes les 5 s : une ligne STAT qui dit où ça coince (pad, jeu, serveur). Si le pad répond mal, regarde quelle
    colonne change juste avant : écart pad max (WiFi), retard boucle (serveur surchargé), écart images / PERF jeu (jeu lent)."""
    cpu_av = time.process_time()
    while True:
        lag = 0.0
        for _ in range(50):                     # 50 x 0,1 s ; le dépassement du sleep = retard de la boucle asyncio
            t = time.time()
            await asyncio.sleep(0.1)
            lag = max(lag, time.time() - t - 0.1)
        silence = time.time() - st["t_pad"] if st["t_pad"] else -1
        cpu, cpu0 = time.process_time(), cpu_av
        cpu_av = cpu
        log("STAT pad: %d msg, %d chgt, écart max %d ms, dernier il y a %.1f s | jeu: %d img (%d identiques non envoyées), écart max %d ms, encodage max %d ms | serveur: cpu %.0f %%, retard boucle max %d ms | matrices: %d"
            % (st["pad_msg"], st["pad_chg"], st["pad_ecart"] * 1000, silence, st["img"], st["ident"], st["img_ecart"] * 1000, st["enc"] * 1000,
               (cpu - cpu0) / 5.0 * 100, lag * 1000, len(matrices)))
        log(etat_pi())
        try:                                    # dernière ligne PERF écrite par runner.py dans son fichier d'erreurs
            with open(etat["err"] or ERRS[0], "rb") as f:
                f.seek(0, 2)
                f.seek(max(0, f.tell() - 1500))
                lignes = f.read().decode(errors="replace").splitlines()
                perf = [l for l in lignes if l.startswith("PERF")]
                profs = [l for l in lignes if l.startswith("PROF")][-1:]
            if perf:
                log(perf[-1])
            for l in profs:                     # profil des images lentes (une seule fois par lancement du jeu)
                if l != st.get("prof_vu"):
                    st["prof_vu"] = l
                    log(l)
        except OSError:
            pass
        st.update(pad_msg=0, pad_chg=0, pad_ecart=0.0, img=0, ident=0, img_ecart=0.0, enc=0.0)


async def envoi(send, evt):
    """Envoie à la matrice seulement la DERNIÈRE image et le DERNIER ordre du calque : une matrice lente saute
    des images au lieu de s'étouffer (le calque, lui, est dessiné par la matrice : il reste fluide).
    send = coroutine qui envoie un message (WebSocket ou USB)."""
    vu_img = vu_cal = -1
    try:
        while True:
            try:
                await asyncio.wait_for(evt.wait(), 1)
            except asyncio.TimeoutError:
                vu_cal = -1                       # rien depuis 1 s : on renvoie l'ordre du calque (la matrice USB y lit que le serveur est là)
            evt.clear()
            if etat["seq_cal"] != vu_cal:
                vu_cal = etat["seq_cal"]
                await send(calque.message())
            if etat["derniere"] and etat["seq_img"] != vu_img:
                vu_img = etat["seq_img"]
                await send(etat["derniere"])
    except Exception as e:
        log("envoi vers la matrice interrompu :", repr(e))


# ---------- matrice branchée en USB (MATRICE_SERIE) ----------
def trame(m):
    return b"\xa5\x5a" + len(m).to_bytes(2, "little") + m + bytes((sum(m) & 255,))


def port_usb():
    if SERIE != "auto":
        return SERIE
    from serial.tools import list_ports
    return next((p.device for p in list_ports.comports() if p.vid == 0x1A86), None)   # puce CH343 de la carte matrice


async def pont_usb():
    """Mêmes messages que le WebSocket, encadrés pour la liaison série. Se rebranche seul si le câble saute."""
    import serial
    loop = asyncio.get_running_loop()
    attente_loguee = False
    while True:
        try:
            p = port_usb()
            if not p:
                raise OSError("aucune carte CH343 trouvée")
            s = serial.Serial()
            s.port, s.baudrate, s.timeout, s.write_timeout = p, BAUD, 0.5, 2
            s.dtr = s.rts = False                  # évite que l'ouverture du port redémarre la carte
            s.open()
        except Exception as e:
            if not attente_loguee:
                log("matrice USB : en attente (%s)" % e)
                attente_loguee = True
            await asyncio.sleep(2)
            continue
        attente_loguee = False
        log("matrice USB ouverte sur %s à %d bauds" % (p, BAUD))

        async def ecrire(m):
            try:
                await loop.run_in_executor(None, s.write, trame(m))
            except serial.SerialTimeoutException:   # matrice trop lente : ce message est perdu (elle se resynchronise), pas de coupure
                s.reset_output_buffer()
                log("matrice USB : écriture trop lente, message perdu")

        async def lire():                          # les lignes que la matrice écrit (démarrage, stats) vont dans le journal
            tampon = b""
            try:
                while True:
                    tampon += await loop.run_in_executor(None, lambda: s.read(max(1, s.in_waiting)))
                    *lignes, tampon = tampon.split(b"\n")
                    tampon = tampon[-500:]
                    for l in lignes:
                        if l.strip():
                            log("matrice :", l.decode(errors="replace").strip())
            except Exception as e:
                log("matrice USB : lecture interrompue :", repr(e))

        evt = asyncio.Event()
        matrices[s] = evt
        calque.demarre = False                    # nouvelle connexion : animation de connexion jusqu'au premier appui
        calque_change()
        evt.set()
        taches = [asyncio.create_task(envoi(ecrire, evt)), asyncio.create_task(lire())]
        try:
            await asyncio.wait(taches, return_when=asyncio.FIRST_COMPLETED)
        finally:
            for t in taches:
                t.cancel()
            matrices.pop(s, None)
            s.close()
        log("matrice USB perdue")
        await asyncio.sleep(1)


async def ws_matrice(req):
    if refuse(req):
        return web.Response(status=401)
    ws = web.WebSocketResponse(heartbeat=30, protocols=("arduino",))
    await ws.prepare(req)
    evt = asyncio.Event()
    matrices[ws] = evt
    tache = asyncio.create_task(envoi(ws.send_bytes, evt))
    t0 = time.time()
    log("matrice connectée (%s)" % req.remote)
    calque.demarre = False                    # nouvelle connexion : animation de connexion jusqu'au premier appui
    calque_change()
    evt.set()                                 # état courant du calque + dernière image dès la connexion
    try:
        async for _ in ws:
            pass
    finally:
        tache.cancel()
        matrices.pop(ws, None)
        log("matrice déconnectée après %.0f s (code %s, erreur %s)" % (time.time() - t0, ws.close_code, ws.exception()))
    return ws


async def demarrage(app):
    global verrou
    verrou = asyncio.Lock()
    log("version %s démarrée (port %s)" % (VERSION, os.environ.get("PORT", 8080)))
    VERS.mkdir(exist_ok=True)
    if not list(VERS.glob("jeu-*.py")):
        sauver_version()
    app["moniteur"] = asyncio.create_task(moniteur())
    log("jeu au départ :", await lancer(JEU) or "ok")
    if SERIE:
        app["usb"] = asyncio.create_task(pont_usb())


app = web.Application()
app.add_routes([web.get("/pad", ws_pad), web.get("/matrice", ws_matrice), web.get("/dernier.wav", dernier_wav)])
app.on_startup.append(demarrage)
if __name__ == "__main__":
    web.run_app(app, port=int(os.environ.get("PORT", 8080)))
