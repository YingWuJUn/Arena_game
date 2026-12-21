"""Small desktop launcher for local EP2 matches."""
import json
from pathlib import Path
import queue
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import ttk, messagebox, filedialog
import webbrowser

ROOT = Path(__file__).resolve().parent
ROSTER = json.loads((ROOT / "results/ep2/roster.json").read_bytes())
MAPS = dict(zip("阿拉伯旷野 高地峡谷 黑森林隘口 泥沼群岛 黄金盆地 帝国双城 四方会战".split(),
                "arabia highland black_forest wetlands gold_rush imperial_siege four_winds".split()))
BOTS = list(ROSTER) + ["strong", "weak", "starter", "hydrogen"]


def main():
    app = tk.Tk()
    app.title("史诗 AI 战争模拟器 · EP2 霸主时代")
    area = ttk.Frame(app, padding=20)
    area.grid(sticky="nsew")
    app.columnconfigure(0, weight=1)
    area.columnconfigure(1, weight=1)
    ttk.Label(area, text="选择地图与参赛程序", font=("", 15, "bold")).grid(
        row=0, column=0, columnspan=3, sticky="w", pady=(0, 16))
    ttk.Label(area, text="地图").grid(row=1, column=0, sticky="w")
    terrain = ttk.Combobox(area, values=list(MAPS), state="readonly", width=38)
    terrain.current(0)
    terrain.grid(row=1, column=1, sticky="ew", padx=12)
    players, picks = [], []

    def choose(slot):
        source = filedialog.askopenfilename(filetypes=[("C++", "*.cpp")])
        if source:
            players[slot].set(source)

    for i, key in enumerate(["astra", "sol", "carbon", "mythos"]):
        ttk.Label(area, text="蓝红绿紫"[i] + "方").grid(row=i+2, column=0, sticky="w")
        player = ttk.Combobox(area, values=BOTS, width=38)
        player.set(key)
        player.grid(row=i+2, column=1, sticky="ew", padx=12, pady=5)
        players.append(player)
        btn = ttk.Button(area, text="选择源码", command=lambda i=i: choose(i))
        btn.grid(row=i+2, column=2)
        picks.append(btn)
    ttk.Label(area, text="种子").grid(row=6, column=0, sticky="w")
    seed = ttk.Entry(area)
    seed.grid(row=6, column=1, sticky="ew", padx=12)
    ttk.Label(area, text="留空用首图").grid(row=6, column=2)
    output = tk.Text(area, height=10, width=70, wrap="word", state="disabled")
    output.grid(row=8, column=0, columnspan=3, sticky="ew")
    messages = queue.Queue()

    def mode(event=None):
        state = "normal" if MAPS[terrain.get()] == "four_winds" else "disabled"
        for widget in players[2:] + picks[2:]:
            widget.configure(state=state)

    def log(text):
        output.configure(state="normal")
        output.insert("end", text + "\n")
        output.see("end")
        output.configure(state="disabled")

    def run(args):
        try:
            proc = subprocess.run([sys.executable, "-X", "utf8", "scripts/reproduce.py", *args],
                                  cwd=ROOT, capture_output=True, encoding="utf8", errors="replace",
                                  creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            messages.put((proc.returncode, proc.stdout.strip(), proc.stderr.strip()))
        except OSError as e:
            messages.put((1, "", str(e)))

    def finish():
        if messages.empty():
            app.after(200, finish)
            return
        code, out, error = messages.get()
        launch.configure(state="normal")
        log(out)
        if code:
            log(error)
            messagebox.showerror("对局未完成", (error or out)[-600:])
        else:
            page = Path(out.splitlines()[-1])
            webbrowser.open(page.as_uri())

    def play():
        theme = MAPS[terrain.get()]
        count = 4 if theme == "four_winds" else 2
        args = ["--match", *(p.get() for p in players[:count]), "--theme", theme, "--html"]
        if seed.get().strip():
            args.extend(["--seed", seed.get().strip()])
        launch.configure(state="disabled")
        log("正在编译并对战，首次编译可能需要几分钟。")
        threading.Thread(target=run, args=(args,), daemon=True).start()
        app.after(200, finish)

    terrain.bind("<<ComboboxSelected>>", mode)
    mode()
    launch = ttk.Button(area, text="开始对局并打开三维回放", command=play)
    launch.grid(row=7, column=0, columnspan=2, sticky="ew", pady=16, padx=(0, 12))
    ttk.Button(area, text="查看榜单", command=lambda: webbrowser.open(
        (ROOT / "docs/index.html").as_uri())).grid(row=7, column=2)
    app.mainloop()


if __name__ == "__main__":
    main()
