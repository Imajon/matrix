"""Teste le serveur depuis le PC : python tester-serveur.py IP_DU_PI [TOKEN]
Le token est lu dans token.txt s'il n'est pas donné."""
import asyncio, sys, time
from pathlib import Path
import aiohttp

ip = sys.argv[1]
tok = sys.argv[2] if len(sys.argv) > 2 else Path(__file__).with_name("token.txt").read_text().split()[0]
base = "http://%s:8080" % ip


async def main():
    async with aiohttp.ClientSession() as s:
        # 1. mauvais token -> doit etre refuse (401)
        async with s.get(base + "/dernier.wav?k=faux") as r:
            print("mauvais token  :", "OK (refuse)" if r.status == 401 else "PROBLEME, code %d" % r.status)
        # 2. matrice factice : doit recevoir des images
        async with s.ws_connect(base + "/matrice?k=" + tok) as m, s.ws_connect(base + "/pad?k=" + tok) as p:
            print("connexion      : OK (matrice + pad)")
            n, t0, taille = 0, time.time(), 0
            await p.send_bytes(bytes([1, 0b000001]))       # appuie sur un bouton
            while time.time() - t0 < 3:
                try:
                    msg = await m.receive(timeout=3)
                except asyncio.TimeoutError:
                    break
                if msg.type == aiohttp.WSMsgType.BINARY:
                    n += 1
                    taille = len(msg.data)
            await p.send_bytes(bytes([1, 0]))
            print("images recues  : %d en 3 s, %d octets chacune %s" % (n, taille, "OK" if n > 10 else "PROBLEME (jeu.py qui ne tourne pas ?)"))


asyncio.run(main())
