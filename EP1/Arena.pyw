"""Windows desktop entry for paired matches. Start with pythonw Arena.pyw."""
from datetime import datetime
from pathlib import Path
import os
import subprocess
import sys
import tkinter as tk
from tkinter import ttk, filedialog, messagebox
from arena.mapgen import THEME_NAMES

ROOT = Path(__file__).resolve().parent
PYTHON = Path(sys.executable).with_name('python.exe') if os.name == 'nt' else Path(sys.executable)
THEMES = THEME_NAMES    # D86: plain, swamp, guild, bastion


class App:
    def __init__(self, win):
        self.win = win
        win.title('史诗 AI 战争模拟器  /  策略对测')
        win.minsize(610, 520)
        body = ttk.Frame(win, padding=20)
        body.pack(fill='both', expand=True)
        body.columnconfigure(0, weight=1)
        body.rowconfigure(2, weight=1)
        ttk.Label(body, text='策略对测', font=('Microsoft YaHei', 18, 'bold')).grid(sticky='w')
        ttk.Label(body, text='选中至少两个 bot。每组对手在同一张地图上交换阵营各打一场。').grid(sticky='w', pady=6)
        self.names = tk.Listbox(body, selectmode='multiple', exportselection=False, height=11,
                                font=('Consolas', 11), selectbackground='#225c82')
        self.names.grid(row=2, column=0, sticky='nsew')
        self.paths = []
        selected_count = 0
        for name in ('weak', 'strong'):
            p = ROOT / 'sparring' / name
            if (p / 'bot.py').is_file():
                self.add(p, True)
                selected_count += 1
        for name in ('vanguard', 'starter'):
            p = ROOT / 'bots' / name
            if (p / 'bot.py').is_file():
                self.add(p, selected_count < 2 and name == 'vanguard')
                if selected_count < 2 and name == 'vanguard':
                    selected_count += 1
        for path in sorted((ROOT / 'submissions').glob('*/bot.py')):
            pick = selected_count < 2 and path.parent.name in ('hydrogen', 'terra')
            self.add(path.parent, pick)
            if pick:
                selected_count += 1
        self.names.bind('<<ListboxSelect>>', self.refresh)
        tools = ttk.Frame(body)
        tools.grid(row=2, column=1, padx=(10, 0), sticky='n')
        ttk.Button(tools, text='添加目录', command=self.browse).pack(fill='x')
        ttk.Button(tools, text='取消选择', command=self.clear).pack(fill='x', pady=6)
        ttk.Button(tools, text='历史回放', command=self.history).pack(fill='x')
        grid = ttk.LabelFrame(body, text='战局', padding=8)
        grid.grid(columnspan=2, pady=9, sticky='ew')
        self.checks = {}
        for i, (key, label) in enumerate(THEMES.items()):
            v = self.checks[key] = tk.BooleanVar(value=True)
            ttk.Checkbutton(grid, text=label, variable=v, command=self.refresh).grid(row=i // 4, column=i % 4, sticky='w')
            grid.columnconfigure(i % 4, weight=1)
        row = ttk.Frame(body)
        row.grid(columnspan=2, sticky='ew')
        ttk.Label(row, text='地图种子').pack(side='left')
        self.seeds = tk.StringVar(value='806846')
        self.seeds.trace_add('write', self.refresh)
        ttk.Entry(row, textvariable=self.seeds, width=23).pack(side='left', padx=8)
        ttk.Label(row, text='并行场数').pack(side='left')
        self.workers = tk.StringVar(value='2')
        ttk.Combobox(row, values=['1', '2', '3', '4'], width=4, textvariable=self.workers, state='readonly').pack(side='left', padx=6)
        self.go = ttk.Button(row, text='开始对测', command=self.start)
        self.go.pack(side='right')
        self.status = ttk.Label(body)
        self.status.grid(columnspan=2, sticky='w', pady=(10, 0))
        ttk.Label(body, text='仅运行可信 bot。当前环境为进程级隔离。EP1 官方种子：679780 905032 806846 144978 577043').grid(columnspan=2, sticky='w')
        self.proc = None
        self.refresh()
        win.protocol('WM_DELETE_WINDOW', self.close)

    def add(self, path, select=True):
        if path not in self.paths:
            self.paths.append(path)
            labels = {'weak': '弱档陪练 · weak', 'strong': '强档陪练 · strong',
                      'vanguard': '公开示例 · vanguard', 'starter': '初始模板 · starter'}
            tag = labels.get(path.name, path.name) if path.parent in (ROOT / 'sparring', ROOT / 'bots') else path.name
            self.names.insert('end', tag)
        if select:
            self.names.selection_set(self.paths.index(path))

    def browse(self):
        s = filedialog.askdirectory(title='选择包含 bot.py 的目录')
        if s:
            if not (Path(s) / 'bot.py').is_file():
                return messagebox.showerror('目录不正确', '没有找到 bot.py')
            self.add(Path(s))
            self.refresh()

    def history(self):
        folder = ROOT / 'runs'
        folder.mkdir(exist_ok=True)
        path = filedialog.askopenfilename(initialdir=str(folder), filetypes=[('离线回放', '*.html')])
        if path:
            os.startfile(path)

    def clear(self):
        self.names.selection_clear(0, 'end')
        self.refresh()

    def refresh(self, *_):
        if self.proc is not None:
            return
        self.bots = [self.paths[i] for i in self.names.curselection()]
        self.maps = [k for k, v in self.checks.items() if v.get()]
        try:
            self.ids = sorted({int(x) for x in self.seeds.get().replace(',', ' ').replace('，', ' ').split()})
        except ValueError:
            self.ids = []
        n = len(self.bots)
        self.count = n * (n - 1) * len(self.maps) * len(self.ids)
        unique = len({b.name.casefold() for b in self.bots}) == n
        self.go.configure(state='normal' if self.count and unique else 'disabled')
        self.status.configure(text=f'{n} 名选手 · {len(self.maps)} 个战局 · {len(self.ids)} 个种子 · 共 {self.count} 局'
                              if unique else '请使用不同的 bot 目录名')

    def start(self):
        self.out = ROOT / 'runs' / datetime.now().strftime('lab_%Y%m%d_%H%M%S_%f')
        self.out.parent.mkdir(exist_ok=True)
        self.log = self.out.with_suffix('.log')
        args = [str(PYTHON), '-X', 'utf8', 'tools/strategy_lab.py', *map(str, self.bots),
                '--themes', *self.maps, '--seeds', *map(str, self.ids), '--workers', self.workers.get(), '--out', str(self.out)]
        flags = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0
        try:
            with self.log.open('w', encoding='utf8') as f:
                self.proc = subprocess.Popen(args, cwd=ROOT, stdout=f, stderr=subprocess.STDOUT, creationflags=flags)
        except OSError as ex:
            return messagebox.showerror('启动失败', str(ex))
        self.go.configure(state='disabled')
        self.poll()

    def poll(self):
        if self.proc.poll() is None:
            path = self.out / 'results.jsonl'
            n = len(path.read_bytes().splitlines()) if path.exists() else 0
            self.status.configure(text=f'已完成 {n} / {self.count} 局 · 结果写入 {self.out.name}')
            self.win.after(700, self.poll)
            return
        ok = self.proc.returncode == 0
        self.proc = None
        self.refresh()
        if ok:
            os.startfile(self.out / 'Arena.html')
        else:
            messagebox.showerror('对测未完成', f'请查看日志 {self.log}')

    def close(self):
        if not self.proc or messagebox.askyesno('对测进行中', '关闭窗口后对测会在后台继续，结束时请从历史回放打开。继续关闭？'):
            self.win.destroy()


if __name__ == '__main__':
    window = tk.Tk()
    App(window)
    window.mainloop()
