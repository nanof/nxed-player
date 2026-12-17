"""El .html abierto como fichero (file://, como con doble clic) en Edge o Chrome sin ventana, con un perfil temporal y en silencio:
empieza con los botones tactiles, guarda, cierra el navegador, lo abre otra vez y carga. Necesita node 22 o posterior.

    python dev/browser.py juego.html carpeta_de_capturas
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

JS = r"""
const [,, exe, perfil, url, out] = process.argv, fs = require('fs'), {spawn} = require('child_process');
const D = ms => new Promise(r => setTimeout(r, ms));
async function sesion(f) {
  fs.rmSync(perfil + '/DevToolsActivePort', {force: true});
  const p = spawn(exe, ['--headless=new', '--remote-debugging-port=0', '--user-data-dir=' + perfil, '--mute-audio', '--no-first-run', '--window-size=420,820', 'about:blank']);
  let puerto;
  for (let i = 0; i < 100 && !puerto; i++) { await D(100); try { puerto = fs.readFileSync(perfil + '/DevToolsActivePort', 'utf8').split('\n')[0]; } catch (e) {} }
  const t = (await (await fetch(`http://127.0.0.1:${puerto}/json`)).json()).find(t => t.type === 'page');
  const ws = new WebSocket(t.webSocketDebuggerUrl), espera = {}; let n = 0;
  await new Promise(r => ws.onopen = r);
  ws.onmessage = m => { m = JSON.parse(m.data); if (espera[m.id]) espera[m.id](m); };
  const cdp = (method, params = {}) => new Promise(r => { espera[++n] = r; ws.send(JSON.stringify({id: n, method, params})); });
  const js = async e => { const r = (await cdp('Runtime.evaluate', {expression: e, awaitPromise: true, returnByValue: true})).result; return r.exceptionDetails ? 'ERROR ' + r.exceptionDetails.exception.description : r.result.value; };
  const toca = async (sel, ms) => {
    const [x, y] = await js(`(() => { const r = document.querySelector('${sel}').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
    await cdp('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x, y}]}); await D(ms);
    await cdp('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []}); await D(200);
  };
  const foto = async f => fs.writeFileSync(`${out}/${f}.png`, Buffer.from((await cdp('Page.captureScreenshot')).result.data, 'base64'));
  try {
    await cdp('Emulation.setDeviceMetricsOverride', {width: 390, height: 800, deviceScaleFactor: 2, mobile: true});
    await cdp('Emulation.setTouchEmulationEnabled', {enabled: true});
    await cdp('Page.navigate', {url}); await D(1500);
    await toca('#start', 60); await D(1500);
    await f({js, toca, foto});
  } finally { await cdp('Browser.close').catch(() => 0); if (p.exitCode === null) await Promise.race([new Promise(r => p.once('exit', r)), D(4000)]); if (p.exitCode === null) p.kill(); }
}
(async () => {
  await sesion(async ({js, toca, foto}) => {
    console.log(await js('location.protocol'), await js('running + " " + ctx.state'));
    await toca('[data-d="5"]', 250); await D(2000); await toca('[data-d="5"]', 250); await D(2500);
    await foto('antes'); await toca('[data-d="1"]', 1200); await toca('#save', 60); await foto('guardada'); console.log(await js('$("notice").textContent'));
  });
  await sesion(async ({js, toca, foto}) => { await toca('#load', 60); await foto('cargada'); console.log(await js('$("notice").textContent')); });
})();
"""
EXES = [Path(os.environ.get(v, "")) / r for r in (r"Microsoft\Edge\Application\msedge.exe", r"Google\Chrome\Application\chrome.exe")
        for v in ("ProgramFiles(x86)", "ProgramFiles")]


def main() -> None:
    exe = next(e for e in EXES if e.is_file())
    out = Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        js = Path(d) / "prueba.js"
        js.write_text(JS, encoding="utf-8")
        subprocess.run(["node", js, exe, Path(d) / "perfil", Path(sys.argv[1]).resolve().as_uri(), out], check=True, timeout=90)


if __name__ == "__main__":
    main()
