# Serveur de la borne : pad (boutons + micro) -> jeu.py tourne ici -> images vers la matrice.
# Maintenir le bouton PARLER du pad = parler : la phrase est transcrite (Mistral Voxtral),
# l'IA réécrit jeu.py, le jeu redémarre. « annule » revient à la version d'avant.
# La matrice montre une animation pendant qu'on parle, puis le texte transcrit et le résultat.
# Env : MISTRAL_API_KEY (obligatoire), TOKEN (conseillé), PORT, DEBUG=1 (affiche aussi le code de l'IA et les boutons).
# Lancer : python server.py
import ast, asyncio, io, os, re, shutil, sys, time, wave
from array import array
from itertools import groupby
from pathlib import Path
import aiohttp
from aiohttp import web
from overlay import Calque

VERSION = "2026-11-29a"   # à changer à chaque modif : affichée au démarrage pour vérifier que la mise à jour est bien celle qui tourne
print("=== serveur borne voix, version %s (images : octet de type + données) ===" % VERSION, flush=True)

ICI = Path(__file__).parent
JEU, VERS = ICI / "jeu.py", ICI / "versions"
RATE, W, H = 16000, 64, 64
FRAME = W * H * 2
TOKEN = os.environ.get("TOKEN", "")
CLE = os.environ["MISTRAL_API_KEY"]
DEBUG = os.environ.get("DEBUG") == "1"
OK_IMPORT = {"math", "random", "time"}

etat = {"proc": None, "pump": None, "btn": 0, "ptt": False, "audio": bytearray(), "derniere": None, "t_ptt": 0.0}
matrices = {}   # websocket -> événement « nouvelle image disponible »
calque = Calque()
verrou = None   # créé au démarrage (dépend de la boucle asyncio)


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


SYSTEME = """Tu écris des jeux Python pour une matrice de LED 64x64 pilotée par un joystick 4 directions et 2 boutons.
Réponds UNIQUEMENT avec le fichier jeu.py complet dans un bloc ```python, rien d'autre.
Interface imposée (ne la change jamais) :
  def setup():            # (ré)initialise l'état du jeu
  def update(btn, dt):    # btn = entier de bits ; dt en secondes. Constantes DÉJÀ définies (ne les redéfinis pas) :
                          # GAUCHE, DROITE, HAUT, BAS (joystick), A, B (boutons). Test : if btn & GAUCHE:
  def draw(fb):           # dessine l'image
fb : fb.clear((r,g,b)), fb.pixel(x,y,(r,g,b)), fb.rect(x,y,w,h,(r,g,b)). Écran 64x64, (0,0) en haut à gauche, couleurs 0-255.
Règles : imports autorisés = math, random, time seulement ; pas de print, pas de fichier, pas de réseau, pas de boucle infinie ;
update+draw doivent rester rapides (< 30 ms) ; pas de texte à l'écran (dessine des formes).
Modification : change seulement ce qui est demandé et garde tout le reste du jeu tel quel."""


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
        texte = (await r.json()).get("text", "").strip()
    log("STT (%.1f s)" % (time.time() - t0))
    return texte


# ---------- texte -> code ----------
async def ia(s, code, demande, erreur):
    msg = "Jeu actuel :\n```python\n%s\n```\nDemande : %s" % (code, demande)
    if erreur:
        msg += "\nTa version précédente a échoué :\n%s\nCorrige." % erreur
    t0 = time.time()
    async with s.post("https://api.mistral.ai/v1/chat/completions",
                      headers={"Authorization": "Bearer " + CLE},
                      json={"model": "mistral-large-latest", "temperature": 0.2,
                            "messages": [{"role": "system", "content": SYSTEME},
                                         {"role": "user", "content": msg}]}) as r:
        j = await r.json()
    try:
        c = j["choices"][0]["message"]["content"]
    except (KeyError, IndexError):
        log("IA ERREUR :", str(j)[:300])
        return None
    if isinstance(c, list):   # certains modèles renvoient une liste de morceaux
        c = "".join(p.get("text", "") for p in c if isinstance(p, dict))
    m = re.search(r"```(?:python)?\n(.*?)```", c, re.S)
    code = m.group(1) if m else None
    log("IA (%.1f s) : %s" % (time.time() - t0, "%d lignes de code" % code.count("\n") if code else "pas de bloc de code"))
    if DEBUG:
        log("--- réponse de l'IA ---\n" + c + "\n--- fin ---")
    return code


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


def encoder(f):
    """Image -> message pour la matrice. Octet 1 : suites [nombre, couleur 16 bits] (légère, tient dans une seule
    fenêtre TCP de l'ESP32) ; octet 0 : image brute si la compression ne gagne rien."""
    out = bytearray(b"\x01")
    for c, run in groupby(memoryview(f).cast("H")):
        n = sum(1 for _ in run)
        while n > 255:
            out += bytes((255, c & 255, c >> 8))
            n -= 255
        out += bytes((n, c & 255, c >> 8))
    return bytes(out) if len(out) < len(f) else b"\x00" + f


async def pompe(p):
    try:
        while True:
            f = calque.appliquer(await p.stdout.readexactly(FRAME))   # animation / texte par-dessus le jeu
            etat["derniere"] = encoder(f)
            for evt in matrices.values():     # chaque matrice envoie la dernière image dès qu'elle est prête
                evt.set()
    except asyncio.IncompleteReadError:
        log("le jeu s'est arrêté :", (ICI / "runner.err").read_text(errors="replace")[-300:])


async def lancer(chemin):
    """Démarre chemin ; None si 10 images de suite sortent sans plantage, sinon le message d'erreur."""
    await arreter()
    env = {k: v for k, v in os.environ.items() if k not in ("MISTRAL_API_KEY", "TOKEN")}  # le jeu ne voit pas la clé
    with open(ICI / "runner.err", "wb") as err:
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
        return (ICI / "runner.err").read_text(errors="replace")[-500:] or "aucune image en 5 s"
    etat["proc"] = p
    etat["pump"] = asyncio.create_task(pompe(p))
    envoyer_btn()
    return None


def sauver_version():
    n = len(list(VERS.glob("jeu-*.py")))
    shutil.copy(JEU, VERS / ("jeu-%03d.py" % n))
    return n


async def commande(texte):
    """Applique l'ordre vocal ; renvoie "OK", "ECHEC" ou "ANNULE" (affiché sur la matrice)."""
    async with verrou:
        if texte.lower().strip(" .!").startswith("annule"):
            vs = sorted(VERS.glob("jeu-*.py"))
            if len(vs) < 2:
                log("rien à annuler")
                return "RIEN A ANNULER"
            vs[-1].unlink()
            shutil.copy(vs[-2], JEU)
            await lancer(JEU)
            log("annulé -> retour à " + vs[-2].name)
            return "ANNULE"
        base, erreur, essai = JEU.read_text(encoding="utf-8"), "", ICI / "essai.py"
        async with aiohttp.ClientSession() as s:
            for tentative in (1, 2):
                log("IA, tentative %d/2..." % tentative)
                code = await ia(s, base, texte, erreur)
                erreur = verifier(code) if code else "pas de code dans la réponse"
                if erreur:
                    log("code refusé :", erreur[:300])
                else:
                    essai.write_text(code, encoding="utf-8")
                    erreur = await lancer(essai)
                    if erreur:
                        log("le jeu plante au démarrage :", erreur[:300])
                if not erreur:
                    shutil.copy(essai, JEU)
                    log("jeu modifié -> versions/jeu-%03d.py" % sauver_version())
                    return "OK"
        await lancer(JEU)   # on revient à la dernière version qui marche
        log("abandon : version précédente conservée")
        return "ECHEC"


async def traiter(pcm):
    try:
        async with aiohttp.ClientSession() as s:
            texte = await transcrire(pcm, s)
        if not texte:
            log("rien compris")
            calque.resultat("RIEN ENTENDU", 2.5)
            return
        log("« %s »" % texte)
        calque.texte(texte)
        calque.resultat(await commande(texte))
    except Exception as e:   # une panne réseau ne doit pas laisser le jeu à l'arrêt
        log("erreur commande :", repr(e))
        calque.resultat("ECHEC")
        if not etat["proc"] or etat["proc"].returncode is not None:
            await lancer(JEU)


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
    async for msg in ws:
        d = msg.data if msg.type == aiohttp.WSMsgType.BINARY else b""
        if len(d) < 2:
            continue
        if d[0] == 1:                           # [1, boutons]  bit6 = parler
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
            etat["ptt"], etat["btn"] = ptt, d[1] & 63
            envoyer_btn()
        elif d[0] == 2 and etat["ptt"] and len(etat["audio"]) < RATE * 2 * 30:   # [2, PCM 16 bits]
            pcm = d[1:][: (len(d) - 1) // 2 * 2]
            etat["audio"] += pcm
            x = array("h", pcm)
            if x:
                calque.entend((sum(v * v for v in x) / len(x)) ** 0.5)   # volume -> animation
    log("pad déconnecté")
    return ws


async def envoi(ws, evt):
    """Envoie à la matrice seulement la DERNIÈRE image : une matrice lente saute des images au lieu de s'étouffer."""
    try:
        while True:
            await evt.wait()
            evt.clear()
            await ws.send_bytes(etat["derniere"])
    except Exception as e:
        log("envoi vers la matrice interrompu :", repr(e))


async def ws_matrice(req):
    if refuse(req):
        return web.Response(status=401)
    ws = web.WebSocketResponse(heartbeat=30, protocols=("arduino",))
    await ws.prepare(req)
    evt = asyncio.Event()
    matrices[ws] = evt
    tache = asyncio.create_task(envoi(ws, evt))
    t0 = time.time()
    log("matrice connectée (%s)" % req.remote)
    if etat["derniere"]:
        evt.set()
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
    log("jeu au départ :", await lancer(JEU) or "ok")


app = web.Application()
app.add_routes([web.get("/pad", ws_pad), web.get("/matrice", ws_matrice), web.get("/dernier.wav", dernier_wav)])
app.on_startup.append(demarrage)
if __name__ == "__main__":
    web.run_app(app, port=int(os.environ.get("PORT", 8080)))
