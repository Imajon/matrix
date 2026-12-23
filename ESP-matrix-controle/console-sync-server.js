// ─────────────────────────────────────────────────────────────────────────────
//  Relais de synchro LAN pour la console des effets (console.html)
//  ---------------------------------------------------------------------------
//  UN seul PC lance ce serveur ; TOUS les PC ouvrent son adresse dans le
//  navigateur -> la console se synchronise (effet plein ecran, cases cochees).
//
//  Lancement (Node.js >= 14, AUCUNE dependance a installer) :
//      node console-sync-server.js
//  puis, sur chaque PC du reseau local, ouvrir :
//      http://<IP-DU-PC-SERVEUR>:8080/
//  (l'adresse IP du PC serveur s'affiche au demarrage ci-dessous.)
//
//  Port modifiable :  PORT=9000 node console-sync-server.js
//
//  Fonctionnement : le serveur SERT console.html et fait un relais temps reel.
//  Chaque client ouvre un flux SSE (/events) pour RECEVOIR, et POSTe (/broadcast)
//  pour EMETTRE. Le serveur renvoie chaque message a tous les autres clients.
//  Meme origine -> pas de souci CORS ni de CSP.
// ─────────────────────────────────────────────────────────────────────────────
const http = require("http");
const fs   = require("fs");
const path = require("path");
const os   = require("os");

const PORT = process.env.PORT || 8080;
const HTML = path.join(__dirname, "console.html");
const CFG  = path.join(__dirname, "console-config.json");   // calage persistant (warp, rotations, cases)

let clients = [];   // reponses SSE ouvertes (une par onglet connecte)

const server = http.createServer((req, res) => {
  // 1) La page elle-meme.
  if (req.method === "GET" && (req.url === "/" || req.url === "/console.html")) {
    fs.readFile(HTML, (err, buf) => {
      if (err) { res.writeHead(500); res.end("console.html introuvable a cote du serveur"); return; }
      res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
      res.end(buf);
    });
    return;
  }

  // 2) Flux SSE : le client ecoute les changements des autres.
  if (req.method === "GET" && req.url === "/events") {
    res.writeHead(200, {
      "Content-Type": "text/event-stream",
      "Cache-Control": "no-cache",
      "Connection": "keep-alive",
      "Access-Control-Allow-Origin": "*",
    });
    res.write(": ok\n\n");                 // amorce
    clients.push(res);
    const ping = setInterval(() => { try { res.write(": ping\n\n"); } catch (_) {} }, 25000);
    req.on("close", () => { clearInterval(ping); clients = clients.filter(c => c !== res); });
    return;
  }

  // 3) Emission : le client POSTe un changement -> on le relaie a tous.
  if (req.method === "POST" && req.url === "/broadcast") {
    let body = "";
    req.on("data", d => { body += d; if (body.length > 1e6) req.destroy(); });
    req.on("end", () => {
      const line = "data: " + body.replace(/[\r\n]+/g, " ") + "\n\n";
      for (const c of clients) { try { c.write(line); } catch (_) {} }
      res.writeHead(204, { "Access-Control-Allow-Origin": "*" });
      res.end();
    });
    return;
  }

  // 3b) Config PERSISTANTE (warp 4 coins, rotations, cases plein ecran…) ecrite
  //     "en dur" dans console-config.json a cote du serveur -> survit a
  //     l'actualisation et se partage entre tous les PC.
  if (req.method === "GET" && req.url === "/config") {
    fs.readFile(CFG, (err, buf) => {
      res.writeHead(200, { "Content-Type": "application/json", "Access-Control-Allow-Origin": "*" });
      res.end((!err && buf && buf.length) ? buf : "{}");
    });
    return;
  }
  if (req.method === "POST" && req.url === "/config") {
    let body = "";
    req.on("data", d => { body += d; if (body.length > 5e6) req.destroy(); });
    req.on("end", () => {
      fs.writeFile(CFG, body, err => { res.writeHead(err ? 500 : 204, { "Access-Control-Allow-Origin": "*" }); res.end(); });
    });
    return;
  }

  // 4) Fichiers statiques (images du mapping, etc.) — sert tout fichier existant
  //    SOUS le dossier du serveur, avec protection anti path-traversal.
  if (req.method === "GET") {
    const rel = decodeURIComponent(req.url.split("?")[0]).replace(/^\/+/, "");
    const abs = path.join(__dirname, rel);
    if (abs.startsWith(__dirname) && fs.existsSync(abs) && fs.statSync(abs).isFile()) {
      const TYPES = { ".png":"image/png", ".jpg":"image/jpeg", ".jpeg":"image/jpeg",
        ".gif":"image/gif", ".webp":"image/webp", ".svg":"image/svg+xml",
        ".css":"text/css", ".js":"text/javascript", ".json":"application/json",
        ".mp4":"video/mp4", ".webm":"video/webm" };
      const ct = TYPES[path.extname(abs).toLowerCase()] || "application/octet-stream";
      res.writeHead(200, { "Content-Type": ct });
      fs.createReadStream(abs).pipe(res);
      return;
    }
  }

  res.writeHead(404); res.end("not found");
});

server.listen(PORT, () => {
  // Affiche les IPv4 locales pour que les autres PC sachent quoi ouvrir.
  const ips = [];
  const ifs = os.networkInterfaces();
  for (const name in ifs) for (const a of ifs[name]) if (a.family === "IPv4" && !a.internal) ips.push(a.address);
  console.log("Console sync demarree.");
  console.log("Ouvre sur CHAQUE PC du reseau local :");
  if (ips.length) ips.forEach(ip => console.log("   http://" + ip + ":" + PORT + "/"));
  else            console.log("   http://<ip-de-ce-PC>:" + PORT + "/");
  console.log("(Ctrl+C pour arreter.)");
});
