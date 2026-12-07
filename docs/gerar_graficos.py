"""Gera os gráficos SVG do README a partir de duas capturas do CapFrameX.

    python -I docs/gerar_graficos.py <captura_sem_fix.json> <captura_com_fix.json>

Usa só a biblioteca padrão. Considera apenas o gameplay (de 40 s até o fim da
captura); os primeiros 40 s são menu e loading.
"""
import json
import sys
from pathlib import Path

INICIO_GAMEPLAY_S = 40
SAIDA = Path(__file__).parent
COR = {"sem": "#d1495b", "com": "#2a9d8f"}
TEXTO = "#8b949e"  # cinza legível no tema claro e no escuro do GitHub
FONTE = "font-family='-apple-system,Segoe UI,Helvetica,Arial,sans-serif'"


def carregar(arq):
    c = json.load(open(arq, encoding="utf-8-sig"))["Runs"][0]["CaptureData"]
    t, ft = c["TimeInSeconds"], c["MsBetweenPresents"]
    pares = [(t[i] - t[0], ft[i]) for i in range(len(ft)) if t[i] - t[0] >= INICIO_GAMEPLAY_S]
    x = [v for _, v in pares]
    s = sorted(x)
    n = len(x)

    def low(p):
        k = max(1, int(n * p))
        return 1000 / (sum(s[-k:]) / k)

    return {
        "pares": pares,
        "fps": 1000 * n / sum(x),
        "low1": low(0.01),
        "low01": low(0.001),
        "acima33": sum(1 for v in x if v > 33.4),
        "acima50": sum(1 for v in x if v > 50),
        "pior": s[-1],
    }


def svg(w, h, corpo):
    return (f"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 {w} {h}' width='{w}' height='{h}' {FONTE}>\n"
            + corpo + "\n</svg>\n")


def legenda(x, y):
    return (f"<rect x='{x}' y='{y - 10}' width='12' height='12' rx='2' fill='{COR['sem']}'/>"
            f"<text x='{x + 18}' y='{y}' font-size='13' fill='{TEXTO}'>Without the fix</text>"
            f"<rect x='{x + 130}' y='{y - 10}' width='12' height='12' rx='2' fill='{COR['com']}'/>"
            f"<text x='{x + 148}' y='{y}' font-size='13' fill='{TEXTO}'>With the fix</text>")


def grafico_fps(sem, com):
    w, h, esq, topo, base = 720, 360, 60, 60, 310
    vmax = 70
    esc = (base - topo) / vmax
    p = [f"<text x='{esq}' y='26' font-size='17' font-weight='600' fill='{TEXTO}'>FPS during gameplay (higher is better)</text>",
         legenda(w - 250, 30)]
    for v in range(0, vmax + 1, 10):
        y = base - v * esc
        p.append(f"<line x1='{esq}' x2='{w - 20}' y1='{y:.1f}' y2='{y:.1f}' stroke='{TEXTO}' stroke-opacity='0.25'/>")
        p.append(f"<text x='{esq - 8}' y='{y + 4:.1f}' font-size='12' text-anchor='end' fill='{TEXTO}'>{v}</text>")
    grupos = [("Average FPS", "fps"), ("1% low", "low1"), ("0.1% low", "low01")]
    largura_grupo = (w - 20 - esq) / len(grupos)
    bw = 70
    for i, (nome, k) in enumerate(grupos):
        cx = esq + largura_grupo * (i + 0.5)
        for j, (rot, d) in enumerate((("sem", sem), ("com", com))):
            v = d[k]
            x = cx - bw - 4 + j * (bw + 8)
            y = base - v * esc
            p.append(f"<rect x='{x:.1f}' y='{y:.1f}' width='{bw}' height='{base - y:.1f}' rx='3' fill='{COR[rot]}'/>")
            p.append(f"<text x='{x + bw / 2:.1f}' y='{y - 6:.1f}' font-size='13' font-weight='600' text-anchor='middle' fill='{TEXTO}'>{v:.1f}</text>")
        p.append(f"<text x='{cx:.1f}' y='{base + 24}' font-size='14' text-anchor='middle' fill='{TEXTO}'>{nome}</text>")
    p.append(f"<line x1='{esq}' x2='{w - 20}' y1='{base}' y2='{base}' stroke='{TEXTO}'/>")
    return svg(w, h, "\n".join(p))


def grafico_frametime(sem, com):
    w, h, esq, topo, base, dir_ = 720, 380, 60, 60, 330, 56
    vmax = 200
    t0 = INICIO_GAMEPLAY_S
    t1 = max(sem["pares"][-1][0], com["pares"][-1][0])
    ex = (w - dir_ - esq) / (t1 - t0)
    ey = (base - topo) / vmax
    p = [f"<text x='{esq}' y='26' font-size='17' font-weight='600' fill='{TEXTO}'>Frame time during gameplay (lower and flatter is better)</text>",
         legenda(w - 250, 48)]
    for v in range(0, vmax + 1, 50):
        y = base - v * ey
        p.append(f"<line x1='{esq}' x2='{w - dir_}' y1='{y:.1f}' y2='{y:.1f}' stroke='{TEXTO}' stroke-opacity='0.25'/>")
        p.append(f"<text x='{esq - 8}' y='{y + 4:.1f}' font-size='12' text-anchor='end' fill='{TEXTO}'>{v} ms</text>")
    for v, rot in ((16.7, "60 FPS"), (33.3, "30 FPS")):
        y = base - v * ey
        p.append(f"<line x1='{esq}' x2='{w - dir_}' y1='{y:.1f}' y2='{y:.1f}' stroke='{TEXTO}' stroke-dasharray='4 4'/>")
        p.append(f"<text x='{w - dir_ + 6}' y='{y + 4:.1f}' font-size='11' fill='{TEXTO}'>{rot}</text>")
    for rot, d in (("sem", sem), ("com", com)):
        pts = " ".join(f"{esq + (t - t0) * ex:.1f},{base - min(v, vmax) * ey:.1f}" for t, v in d["pares"])
        p.append(f"<polyline points='{pts}' fill='none' stroke='{COR[rot]}' stroke-width='1.2' stroke-linejoin='round'/>")
    for s in range(t0, int(t1) + 1, 10):
        x = esq + (s - t0) * ex
        p.append(f"<text x='{x:.1f}' y='{base + 20}' font-size='12' text-anchor='middle' fill='{TEXTO}'>{s} s</text>")
    p.append(f"<line x1='{esq}' x2='{w - dir_}' y1='{base}' y2='{base}' stroke='{TEXTO}'/>")
    return svg(w, h, "\n".join(p))


def main():
    sem, com = carregar(sys.argv[1]), carregar(sys.argv[2])
    (SAIDA / "fps.svg").write_text(grafico_fps(sem, com), encoding="utf-8")
    (SAIDA / "frametime.svg").write_text(grafico_frametime(sem, com), encoding="utf-8")
    for nome, d in (("sem", sem), ("com", com)):
        print(f"{nome}: fps {d['fps']:.1f} | 1% {d['low1']:.1f} | 0,1% {d['low01']:.1f} | >33ms {d['acima33']} | >50ms {d['acima50']} | pior {d['pior']:.0f} ms")


if __name__ == "__main__":
    main()
