# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Install a built RadioFoundry image and the CJK packs, in a window.

The image is one the user already built: the tool takes a .bin, the packs it is to carry, and the serial port. The
codec stays the radio's own, so this is the update path of a radio that already runs RadioFoundry, not the first
install from the manufacturer's firmware (docs/spec/flashing.md).

It runs from any folder: `tools/build-rf-install.cmd` freezes it into one .exe with the flasher and the pack writer
inside, and that file needs neither this checkout nor Python on the machine it runs on.

    python tools/rf-install.py                      from this checkout
    tools/build-rf-install.cmd                       the .exe, dist/rf-install.exe
"""
import os
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, scrolledtext, ttk

TITLE = "RadioFoundry 安装器（保留 codec）"
PACKS = (("A", "pack-a.bin"), ("B", "pack-b.bin"), ("C", "pack-c.bin"))


def _ports():
    """The serial ports this machine has, best effort: the flasher finds the radio on the one picked."""
    try:
        from serial.tools import list_ports
        return [p.device for p in list_ports.comports()]
    except Exception:
        return []


class App:
    def __init__(self, root):
        self.root = root
        self.q = queue.Queue()
        root.title(TITLE)
        root.geometry("760x560")

        frm = ttk.Frame(root, padding=10)
        frm.pack(fill="both", expand=True)

        self.image = tk.StringVar()
        ttk.Label(frm, text="固件 bin（已编译）").grid(row=0, column=0, sticky="w")
        ttk.Entry(frm, textvariable=self.image, width=70).grid(row=0, column=1, sticky="we")
        ttk.Button(frm, text="浏览…", command=lambda: self._pick(self.image, "固件 bin", "*.bin")).grid(
            row=0, column=2, padx=4)

        ttk.Label(frm, text="串口").grid(row=1, column=0, sticky="w", pady=6)
        self.port = tk.StringVar()
        self.port_box = ttk.Combobox(frm, textvariable=self.port, width=18, values=_ports())
        self.port_box.grid(row=1, column=1, sticky="w")
        ttk.Button(frm, text="刷新", command=self._refresh).grid(row=1, column=2, padx=4, sticky="w")

        self.pack_paths = {}
        for i, (letter, default) in enumerate(PACKS):
            var = tk.StringVar()
            self.pack_paths[letter] = var
            ttk.Label(frm, text="资源包 %s" % letter).grid(row=2 + i, column=0, sticky="w")
            ttk.Entry(frm, textvariable=var, width=70).grid(row=2 + i, column=1, sticky="we")
            ttk.Button(frm, text="浏览…", command=lambda v=var: self._pick(v, "资源包", "*.bin")).grid(
                row=2 + i, column=2, padx=4)

        act = ttk.Frame(frm)
        act.grid(row=5, column=0, columnspan=3, sticky="we", pady=10)
        self.b_flash = ttk.Button(act, text="刷固件（保留 codec）", command=self.flash)
        self.b_flash.pack(side="left")
        self.b_packs = ttk.Button(act, text="刷资源包", command=self.flash_packs)
        self.b_packs.pack(side="left", padx=8)

        self.log = scrolledtext.ScrolledText(frm, height=16, state="disabled")
        self.log.grid(row=6, column=0, columnspan=3, sticky="nsew")
        frm.rowconfigure(6, weight=1)
        frm.columnconfigure(1, weight=1)

        root.after(200, self._drain)

    # ---- the window's small helpers ----

    def _pick(self, var, what, pattern):
        p = filedialog.askopenfilename(title="选择%s" % what, filetypes=[(what, pattern), ("所有文件", "*.*")])
        if p:
            var.set(p)

    def _refresh(self):
        self.port_box["values"] = _ports()

    def _say(self, text):
        self.log.configure(state="normal")
        self.log.insert("end", text)
        self.log.see("end")
        self.log.configure(state="disabled")

    def _drain(self):
        while True:
            try:
                item = self.q.get_nowait()
            except queue.Empty:
                break
            if item is None:
                self.b_flash.configure(state="normal")
                self.b_packs.configure(state="normal")
            else:
                self._say(item)
        self.root.after(200, self._drain)

    def _run(self, work):
        self.b_flash.configure(state="disabled")
        self.b_packs.configure(state="disabled")
        self._say("\n=== 开始 ===\n")

        def target():
            try:
                work()
            except SystemExit:
                pass
            except Exception as e:			# the flasher's own message is what the user needs
                self.q.put("失败: %s\n" % e)
            self.q.put(None)

        threading.Thread(target=target, daemon=True).start()

    # ---- the two jobs ----

    def flash(self):
        image = self.image.get().strip()
        if not image or not os.path.isfile(image):
            messagebox.showerror(TITLE, "先选一个固件 bin")
            return
        port = self.port.get().strip()
        if not port:
            messagebox.showerror(TITLE, "先选串口")
            return

        def work():
            from rfoundry.cli import main as rf_main
            argv = ["flash", image, "--port", port, "--codec", "keep", "--yes"]
            self.q.put("rfoundry %s\n" % " ".join(argv))
            rf_main(argv)

        self._run(work)

    def flash_packs(self):
        port = self.port.get().strip()
        if not port:
            messagebox.showerror(TITLE, "先选串口")
            return
        paths = {k: v.get().strip() for k, v in self.pack_paths.items()}
        if not any(paths.values()):
            messagebox.showerror(TITLE, "至少选一个资源包")
            return
        for p in paths.values():
            if p and not os.path.isfile(p):
                messagebox.showerror(TITLE, "找不到 %s" % p)
                return

        def work():
            import rfoundry_packs
            argv = ["--port", port]
            for letter, flag in (("A", "--a"), ("B", "--b"), ("C", "--c")):
                if paths[letter]:
                    argv += [flag, paths[letter]]
            self.q.put("rfoundry_packs.py %s\n" % " ".join(argv))
            rfoundry_packs.main(argv)

        self._run(work)


def main():
    root = tk.Tk()
    try:
        root.tk.call("tk", "scaling", 1.25)
    except tk.TclError:
        pass
    App(root)
    root.mainloop()


if __name__ == "__main__":
    sys.exit(main())
