#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""A local install in a window: tick the features, build this checkout on Windows, flash the image, write the CJK packs.

Everything runs on Windows: make (with Git's sh and its mingw DLLs), the ARM toolchain (arm-none-eabi-gcc under
%LOCALAPPDATA%\rfoundry-toolchain, or wherever the "工具链" field points) and python. The radio work is not
reimplemented: the flash runs tools/rfoundry and keeps the radio's own codec (only a first install from the
manufacturer's firmware writes one, with the stock file), and the packs run tools/rfoundry_packs.py over the debug link.
Each step of the radio work gets a console, because both ask questions and show progress on a terminal.

    python tools/local-install-gui.py

The steps and their switches (docs/build-config.md, docs/spec/cjk-pack.md 8) are the command line's:
    make BOARD=<board> CONFIG_<NAME>=n BUILD=build/<board>      the image, build/<board>/rfoundry_<board>.bin
    rfoundry flash <image> --board <board> --stock <stock file> the image and its codec, over DFU
    rfoundry_packs.py --port <COM> --a/--b/--c <pack>.bin      the packs, over the debug link
"""
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, scrolledtext, ttk

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CREATE_NEW_CONSOLE = 0x00000010


ZH = {
	'FM': ('调频收发', '模拟 FM 收发'),
	'SUBTONE': ('亚音', 'CTCSS / DCS 编解码（依赖 FM）'),
	'DMR': ('DMR 语音', 'DMR Tier II 语音：调制解调、呼叫、AMBE FEC、声码器'),
	'DMR_PRIVACY': ('基本加密', '8/16 位基本语音加密（依赖 DMR）'),
	'DMR_AES': ('AES 加密', 'DMRA AES-256 语音加密（依赖 DMR）'),
	'DMR_TALKER_ALIAS': ('说话人别名', '别名解码，本机名随发（依赖 DMR）'),
	'DMR_GPS': ('DMR 定位', '嵌入 LC 的 GPS 位置收发（依赖 DMR）'),
	'DMR_SMS': ('DMR 短信', 'ETSI 文本与短数据收发（依赖 DMR）'),
	'DMR_TMS': ('TMS 短信', 'TMS 格式短信与 ACK（依赖 DMR_SMS）'),
	'DMR_ARS': ('ARS 注册', '向出席服务器注册（依赖 DMR）'),
	'DMR_LRRP': ('LRRP 定位', '位置请求与应答（依赖 DMR）'),
	'DMR_SIGNALING': ('DMR 信令', 'CSBK 呼叫提示、电台检测（依赖 DMR）'),
	'DMR_EMERGENCY': ('紧急呼叫', '紧急告警与紧急呼叫（依赖 DMR）'),
	'DMR_ROAMING': ('中继漫游', '按信号强度在漫游区内换站（依赖 DMR）'),
	'DMR_TRUNK': ('DMR 集群', 'Tier III 集群，移动台侧，驻留控制信道'),
	'DMR_TRUNK_TX': ('集群发射', '注册、呼叫请求、应答、结束呼叫'),
	'DMR_TRUNK_SUPL': ('集群补充数据', '随呼叫请求的数据、最近听到'),
	'DMR_TRUNK_GW': ('集群网关', 'PSTN、PABX、调度台网关呼叫'),
	'VOICE_CAPTURE': ('语音抓取', '抓最近 32 帧原始语音（接收测试用）'),
	'DMR_IP_GATEWAY': ('DMR 上的 IP', '经 USB 网络或 PPP 的 IP over DMR'),
	'ZONE_SHARE': ('区域分享', '经 DMR 数据分享区域（Share zone to...）'),
	'DMR_UDP_COMPRESS': ('UDP 头压缩', '发送时压缩 UDP/IPv4 头'),
	'NET_TCP': ('TCP', 'USB 网络上给本机服务用的最小 TCP'),
	'NET_KISS': ('KISS over TCP', '8001 端口的 KISS，接 APRS KISS TNC'),
	'NET_HTTP': ('HTTP 状态页', '80 端口的网页、JSON 状态、截图'),
	'NET_HTTP_GZIP': ('gzip 页面', '状态页静态文件按 gzip 存储'),
	'NET_WEBCTL': ('网页面板', '/ws 控制面板：按键与屏幕'),
	'NET_RADIO_UDP': ('区域 UDP 控制', '4191 端口的区域/频道控制（仅电脑侧）'),
	'NET_RIGCTL': ('rigctld', '4532 端口 Hamlib rigctld：频率、模式、PTT、S 表'),
	'NET_APRSIS': ('APRS-IS', '经主机的 APRS-IS 客户端：信标与 iGate 行'),
	'NET_USRP': ('USRP 音频', 'AllStarLink / DVSwitch 音频桥（34001 端口）'),
	'MDNS': ('mDNS', 'USB 网络上的 mDNS/DNS-SD（<host>.local）'),
	'TFTP': ('TFTP', 'USB 网络上 codeplug.bin 读写、info.bin'),
	'TFTP_IDDB': ('ID 库 TFTP', 'iddb.bin 读写与数据库部分'),
	'IDDB_COMPACT': ('紧凑 ID 库', '字典编码名称、ID 差分的紧凑格式'),
	'DMR_CONTROL_STATION': ('控制台模式', '供 PC 调度软件使用的控制台模式'),
	'SNMP': ('SNMP', 'UDP 161 的 SNMPv2c 代理'),
	'SFR': ('同频中继', '单频中继（MMDVM SFR 模式）'),
	'SFR_DUALPATH_RX': ('SFR 双路收', '一路 FEC 失败时采用另一路的语音帧'),
	'SFR_CWID': ('SFR 报时', '独立 SFR 周期播报呼号（摩尔斯）'),
	'USB': ('USB 设备', 'USB 设备（CDC 串口）'),
	'HOSTLINK': ('主机链路', 'MMDVM 热点、CPS 与调试链路'),
	'USB_NETWORK': ('USB 网卡', 'CDC-NCM 网卡（与串口运行时切换）'),
	'USB_SERIAL_REQUEST': ('串口请求', '启动时请求串口的提示'),
	'NET_PPP': ('PPP', '串口上跑 IPv4 PPP'),
	'HOTSPOT': ('热点', 'MMDVM 调制解调 / 热点模式'),
	'HOTSPOT_SPLIT': ('分路双工', '两台机合成一台双工 MMDVM 调制解调器'),
	'VFO': ('手动频率', 'VFO 手动调频（关：只能频道）'),
	'VFO_FM': ('FM VFO', '模拟 FM 手动调频'),
	'VFO_DMR': ('DMR VFO', '手输色码、时隙与呼叫对象'),
	'DEBUGLINK': ('调试链路', '主机口上的分帧调试命令'),
	'DEBUGLINK_DMRIP': ('空中调试链路', 'UDP 3335 上经鉴权的调试命令'),
	'TASK_STACKS': ('任务栈视图', '调试链路显示每个任务的剩余栈'),
	'CPS_OPENFW': ('开放 CPS', '开放固件 CPS 垫片（qdmr 可写频）'),
	'CPS_FAST': ('快速写频', '跳过空白块、CRC-32 比对'),
	'DIAG': ('诊断页', '诊断页面'),
	'BACKLIGHT_TEST': ('背光测试', '设置里调背光 PWM 的测试项'),
	'FONT_XL': ('16x32 字库', '大字体（240 px 以上屏）'),
	'FONT_AA': ('抗锯齿字体', '6x12 起的抗锯齿字体'),
	'FONT_BIG': ('大字号', '240 px 以上彩色屏的大号字'),
	'LANG_ES': ('西班牙语', '电台西班牙语界面'),
	'LANG_IT': ('意大利语', '电台意大利语界面'),
	'LANG_FR': ('法语', '电台法语界面'),
	'LANG_ZH': ('中文', '电台中文界面（含拼音输入法）'),
	'CJK_GLYPHS': ('中文字表', '中文频道名与文本的字表'),
	'CJK_12PX': ('12 像素字面', '12 px 中文字形（配资源包）'),
	'IME_PAGE_KEYS': ('候选翻页键', '候选行打开时 P1/P2 翻页'),
	'LANG_DEFAULT_ES': ('默认西语', '启动语言：西班牙语'),
	'LANG_DEFAULT_IT': ('默认意语', '启动语言：意大利语'),
	'LANG_DEFAULT_FR': ('默认法语', '启动语言：法语'),
	'LANG_DEFAULT_ZH': ('默认中文', '启动语言：中文'),
	'UI_COLOR': ('彩色主题', '彩色屏主题、高亮色、填充状态栏'),
	'UI_SETTINGS': ('设置菜单', '电台里的设置菜单'),
	'SCAN': ('扫描', '频道/区域扫描、VFO 频段扫描、双守'),
	'DUAL_WATCH': ('双守', '双守屏幕：PTT 用哪路、来电在哪路'),
	'KEY_ASSIGN': ('按键分配', '设置 > 按键，与快速键槽'),
	'CHANNEL_LIST': ('频道列表', '按编号列出所有频道'),
	'CHANNEL_EDIT': ('频道编辑', '机上新编频道、从当前设置新建'),
	'ZONE_EDIT': ('区域编辑', '区域内增删移动复制频道'),
	'VOLUME_BAR': ('音量条', '旋钮转动时的音量条'),
	'CONTACT_EDIT': ('联系人编辑', '新建与编辑联系人'),
	'BEEP': ('提示音', '提示音与告警音（PCM）'),
	'SIG_TONES': ('信令音', '通话起始的提示音链'),
	'FM_TX_TONES': ('FM 发送音', '尾音与 1750 Hz 中继访问'),
	'DTMF': ('DTMF', '按住 PTT 时键盘发双音多频'),
	'VOX': ('声控', '按麦克风电平声控发射（未验证）'),
	'REF_TRIM': ('频率微调', '收发共用的参考时钟微调'),
	'BATTERY_SAVE': ('省电', '空闲时 FM 接收占空比省电'),
	'VIBRATE': ('振动', '振动提醒（需要马达）'),
	'GPS': ('GPS', 'GPS 模块驱动与 NMEA 解析'),
	'AM_RX': ('航空 AM', '108-137 MHz 以 AM 接收'),
	'BCAST_FM': ('广播 FM', '接收广播频段的 FM'),
	'RX_EXT': ('扩展接收', '频段表外的只收范围'),
	'AUDIO_PROBE': ('音频探针', '调试链路读写音频芯片寄存器'),
	'STUB_ENTRY': ('RAM 监视入口', '主机口 0x1A 加载闪存访问桩'),
	'CRASH_LOG': ('崩溃记录', 'CPU 故障、栈溢出、堆尽、断言'),
	'CRASH_SCREEN': ('崩溃屏', '设置 > 高级 > 崩溃记录'),
	'CRASH_REPORT': ('崩溃上报', '记录打包成一个 UDP 报文'),
	'WATCHDOG': ('看门狗', '硬件看门狗'),
	'SUPPORT_INFO': ('支持信息', 'About 里的构建来源与硬件身份'),
	'FAULT_TRACE': ('故障追踪', 'CPU 故障在主机 UART 打印寄存器'),
	'NAND_STORAGE': ('NAND 存储', '设置与写频存到 SPI NAND'),
	'APRS': ('APRS', 'APRS 引擎：信标触发、设置、页面'),
	'APRS_AFSK': ('FM 上的 APRS', '1200 baud AFSK 位置、状态与消息'),
	'APRS_DMR': ('DMR 上的 APRS', 'LRRP / UDT 位置上报到网关'),
	'APRS_RX': ('APRS 接收', 'AFSK 解调、站点列表、消息、数字中继'),
	'APRS_IGATE': ('APRS iGate', 'RF 与 APRS-IS 之间的 iGate'),
	'P25': ('P25', 'P25 Phase 1 常规'),
	'P25_TRUNK': ('P25 集群', 'P25 集群系统与频道'),
	'NXDN': ('NXDN', 'NXDN 常规语音'),
	'NXDN_SCRAMBLER': ('NXDN 扰码', 'NXDN 语音扰码'),
	'AIR_RAW': ('空口原始', '空口会话原始符号的调试命令'),
	'GPS_SKY': ('GPS 星空图', '卫星星空图与信号条'),
	'SATELLITE_TLE': ('卫星 TLE', '卫星轨道存储与跟踪'),
}



def toolchain_bin():
	"""Where arm-none-eabi-gcc lives: this machine's download first, then PATH"""
	base = os.path.join(os.environ.get("LOCALAPPDATA", ""), "rfoundry-toolchain")
	if os.path.isdir(base):
		for d in sorted(os.listdir(base)):
			b = os.path.join(base, d, "bin")
			if os.path.isfile(os.path.join(b, "arm-none-eabi-gcc.exe")):
				return b
	found = shutil.which("arm-none-eabi-gcc")
	return os.path.dirname(found) if found else ""


def git_bins():
	"""The sh and the DLLs a Windows GNU make needs: Git for Windows has both"""
	out = []
	for rel in ("mingw64/bin", "usr/bin"):
		d = os.path.join(os.environ.get("ProgramFiles", r"C:\Program Files"), "Git", *rel.split("/"))
		if os.path.isdir(d):
			out.append(d)
	return out


def make_env(tool):
	env = dict(os.environ)
	env["PATH"] = os.pathsep.join([tool] + git_bins() + [env.get("PATH", "")])
	return env


def make_argv(tool, *args):
	"""make for this tree on Windows: shell and toolchain both passed explicitly"""
	argv = ["make", *args, "ARM_GCC_DIR=%s/" % tool.replace("\\", "/")]
	sh = shutil.which("sh")
	if sh:
		argv.append("SHELL=" + sh.replace("\\", "/"))
	return argv


def debug_port():
	"""The radio's debug link port: the USB serial of a radio running RadioFoundry (a DM-1701 family radio enumerates as
	"OpenGD77", the stock firmware's name for it, or as RadioFoundry), or "" when none is plugged in"""
	try:
		from serial.tools import list_ports
	except ImportError:
		return ""
	for p in list_ports.comports():
		name = " ".join(x for x in (p.description, p.manufacturer, p.product) if x)
		if "RadioFoundry" in name or "OpenGD77" in name:
			return p.device
	return ""

def boards():
	"""The radios this tree builds: a directory with a board.mk"""
	d = os.path.join(ROOT, "boards")
	return sorted(n for n in os.listdir(d) if os.path.isfile(os.path.join(d, n, "board.mk")))


def feature_docs():
	"""CONFIG_NAME -> the comments above its line in config/features.mk, which say what it does.

	Descriptions only: the switches themselves come from print-config, which lists the board's FEATURES. features.mk
	also declares numeric build values (the display insets, the air queue), and those are no on/off switch"""
	out, desc = {}, []
	with open(os.path.join(ROOT, "config", "features.mk"), encoding="utf-8") as f:
		for line in f:
			line = line.rstrip("\n")
			if line.startswith("#") and not line.startswith("##"):
				desc.append(line.lstrip("#").strip())
				continue
			m = re.match(r"^(CONFIG_[A-Z0-9_]+)\s*\?=", line)
			if m:
				out[m.group(1)] = " ".join(desc)
				desc = []
			elif line.strip() and not line.lstrip().startswith("#"):
				desc = []
	return out


def changed_switches(chosen, baseline):
	"""CONFIG_NAME=y|n for each switch the operator moved away from the board's default: what make gets on its
	command line.

	Only a name print-config reported as y|n is a switch. Any other (a numeric value such as an inset, or a name this
	make does not have) is dropped, because it is passed through to the compiler as it was written:
	-DCONFIG_DISPLAY_INSET_TOP=n is a bare 'n', and display_uvf.c stops with "'n' undeclared here"."""
	out = []
	for name, on in chosen.items():
		if baseline.get(name) in ("y", "n"):
			value = "y" if on else "n"
			if value != baseline[name]:
				out.append("CONFIG_%s=%s" % (name, value))
	return out



class App(tk.Tk):
	def __init__(self):
		super().__init__()
		self.title("RadioFoundry · 本地安装器（1701 及同树电台）")
		self.geometry("1120x680")
		self.minsize(900, 560)
		self.q = queue.Queue()
		self.proc = None
		self.baseline = {}		# CONFIG_X -> y/n as the board resolves it now
		self.vars = {}			# CONFIG_X -> BooleanVar, the operator's choice
		self.rows = []			# (name, checkbox widget, description label) for the filter
		self._build_ui()
		self.after(100, self._drain)
		try:
			import serial  # noqa: F401
		except ImportError:
			self.q.put(("log", "缺 pyserial：中文包要用它开串口，装一次即可：python -m pip install pyserial"))
		self.after(200, self._load_features)

	# ---------------------------------------------------------------- the window

	def _build_ui(self):
		pad = dict(padx=6, pady=3)
		top = ttk.Frame(self)
		top.pack(fill="x", **pad)

		ttk.Label(top, text="电台").grid(row=0, column=0, sticky="w")
		self.board = tk.StringVar(value="dm1701" if "dm1701" in boards() else boards()[0])
		ttk.Combobox(top, textvariable=self.board, values=boards(), width=12, state="readonly").grid(row=0, column=1, sticky="w")
		ttk.Button(top, text="读取默认功能", command=self._load_features).grid(row=0, column=2, padx=8)
		self.dot = ttk.Label(top, text="…")
		self.dot.grid(row=0, column=3, sticky="w")

		ttk.Label(top, text="工具链").grid(row=0, column=4, padx=(20, 4), sticky="w")
		self.toolchain = tk.StringVar(value=toolchain_bin())
		ttk.Entry(top, textvariable=self.toolchain).grid(row=0, column=5, columnspan=2, sticky="ew")
		ttk.Button(top, text="浏览…", command=self._pick_toolchain).grid(row=0, column=7, padx=4)
		top.columnconfigure(5, weight=1)

		act = ttk.Frame(self)
		act.pack(fill="x", **pad)
		self.b_build = ttk.Button(act, text="① 构建镜像", command=self.build)
		self.b_build.pack(side="left")
		self.b_flash = ttk.Button(act, text="② 刷机（保留 codec）", command=self.flash)
		self.b_flash.pack(side="left", padx=6)
		self.b_packs = ttk.Button(act, text="③ 刷中文资源包", command=self.packs)
		self.b_packs.pack(side="left")
		ttk.Button(act, text="停止", command=self.stop).pack(side="left", padx=10)
		ttk.Button(act, text="打开输出目录", command=self._open_out).pack(side="left")
		ttk.Label(act, text="调试口").pack(side="left", padx=(18, 4))
		self.port = tk.StringVar(value=debug_port() or "COM5")
		ttk.Entry(act, textvariable=self.port, width=8).pack(side="left")
		self.first_install = tk.BooleanVar(value=False)
		ttk.Checkbutton(act, text="首次从原厂固件", variable=self.first_install).pack(side="left", padx=(16, 4))
		ttk.Label(act, text="原厂固件").pack(side="left", padx=(4, 4))
		self.stock = tk.StringVar()
		ttk.Entry(act, textvariable=self.stock).pack(side="left", fill="x", expand=True)
		ttk.Button(act, text="选择…", command=self._pick_stock).pack(side="left", padx=4)
		self._guess_stock()

		mid = ttk.Frame(self)
		mid.pack(fill="both", expand=True, **pad)

		left = ttk.LabelFrame(mid, text="功能（勾选 = 编进镜像；改动的项才传给 make）")
		left.pack(side="left", fill="both", expand=True)
		bar = ttk.Frame(left)
		bar.pack(fill="x", padx=4, pady=4)
		ttk.Label(bar, text="筛选").pack(side="left")
		self.filter = tk.StringVar()
		self.filter.trace_add("write", lambda *a: self._filter())
		ttk.Entry(bar, textvariable=self.filter).pack(side="left", fill="x", expand=True, padx=4)
		ttk.Button(bar, text="全开", command=lambda: self._set_all(True)).pack(side="left")
		ttk.Button(bar, text="全关", command=lambda: self._set_all(False)).pack(side="left", padx=(4, 0))

		self.canvas = tk.Canvas(left, borderwidth=0, highlightthickness=0, width=460)
		scroll = ttk.Scrollbar(left, orient="vertical", command=self.canvas.yview)
		self.list = ttk.Frame(self.canvas)
		self.list.bind("<Configure>", lambda e: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
		self.canvas.create_window((0, 0), window=self.list, anchor="nw")
		self.canvas.configure(yscrollcommand=scroll.set)
		self.canvas.pack(side="left", fill="both", expand=True)
		scroll.pack(side="right", fill="y")
		self.canvas.bind_all("<MouseWheel>", lambda e: self.canvas.yview_scroll(-1 * (e.delta // 120), "units"))

		right = ttk.LabelFrame(mid, text="日志")
		right.pack(side="left", fill="both", expand=True, padx=(8, 0))
		self.log = scrolledtext.ScrolledText(right, height=20, width=64, font=("Consolas", 9))
		self.log.pack(fill="both", expand=True, padx=4, pady=4)
		self.log.configure(state="disabled")

		self.status = ttk.Label(self, text="就绪", relief="sunken", anchor="w")
		self.status.pack(fill="x", side="bottom")

	def _pick_toolchain(self):
		p = filedialog.askdirectory(title="arm-none-eabi-gcc.exe 所在的 bin 目录")
		if p:
			self.toolchain.set(p)

	def _pick_stock(self):
		p = filedialog.askopenfilename(title="选择该电台的原厂固件（提供 codec 和 bootloader key）",
			filetypes=[("Firmware", "*.bin"), ("All files", "*.*")])
		if p:
			self.stock.set(p)

	def _guess_stock(self):
		d = os.path.join(ROOT, "codecs")
		if os.path.isdir(d):
			cands = sorted(f for f in os.listdir(d) if f.lower().endswith(".bin"))
			if cands:
				self.stock.set(os.path.join(d, cands[0]))

	def _set_all(self, on):
		for name, var in self.vars.items():
			var.set(on)

	def _filter(self):
		needle = self.filter.get().strip().lower()
		for name, cb, lbl in self.rows:
			show = not needle or needle in name.lower() or needle in lbl.cget("text").lower()
			if show:
				cb.grid()
				lbl.grid()
			else:
				cb.grid_remove()
				lbl.grid_remove()

	def _open_out(self):
		p = os.path.join(ROOT, "build", self.board.get())
		if os.path.isdir(p):
			os.startfile(p)		# noqa: S606 - opening the explorer on our own output
		else:
			messagebox.showinfo("输出目录", "还没有构建输出：%s" % p)

	def _say(self, text):
		self.log.configure(state="normal")
		self.log.insert("end", text + "\n")
		self.log.see("end")
		self.log.configure(state="disabled")

	def _drain(self):
		try:
			while True:
				kind, data = self.q.get_nowait()
				if kind == "log":
					self._say(data)
				elif kind == "status":
					self.status.configure(text=data)
				elif kind == "features":
					self._fill_features(*data)
				elif kind == "done":
					self._busy(False)
					self.status.configure(text=data)
		except queue.Empty:
			pass
		self.after(100, self._drain)

	def _busy(self, on):
		state = "disabled" if on else "normal"
		for b in (self.b_build, self.b_flash, self.b_packs):
			b.configure(state=state)

	def stop(self):
		if self.proc and self.proc.poll() is None:
			self.proc.terminate()
			self.q.put(("log", "已停止"))

	# ---------------------------------------------------------------- features

	def _load_features(self):
		board = self.board.get()
		self.status.configure(text="读取 %s 的默认功能…" % board)
		threading.Thread(target=self._load_features_bg, args=(board,), daemon=True).start()

	def _load_features_bg(self, board):
		tool = self.toolchain.get().strip()
		if not tool or not os.path.isdir(tool):
			self.q.put(("log", "没有工具链：把 arm-none-eabi-gcc 所在目录填进「工具链」"))
			self.q.put(("done", "缺工具链"))
			return
		argv = make_argv(tool, "-s", "BOARD=%s" % board, "print-config")
		self.q.put(("log", "读取默认功能：%s" % " ".join(argv)))
		try:
			r = subprocess.run(argv, cwd=ROOT, env=make_env(tool), capture_output=True, text=True, timeout=120)
			out = r.stdout
			if r.returncode:
				self.q.put(("log", "读取失败（%d）：%s" % (r.returncode, (r.stderr or "").strip()[-400:])))
		except Exception as e:		# noqa: BLE001 - any failure is the message
			self.q.put(("log", "读取默认功能失败：%s" % e))
			self.q.put(("done", "读取默认功能失败"))
			return
		values = dict(l.split("=", 1) for l in out.splitlines() if "=" in l)
		self.q.put(("log", "读到 %d 个功能开关" % len(values)))
		self.q.put(("features", (board, values)))

	def _fill_features(self, board, values):
		for w in self.list.winfo_children():
			w.destroy()
		self.vars.clear()
		self.rows.clear()
		self.baseline = values
		docs = feature_docs()
		switches = [(n, v) for n, v in values.items() if v in ("y", "n")]
		for i, (short, value) in enumerate(switches):
			var = tk.BooleanVar(value=value == "y")
			cb = ttk.Checkbutton(self.list, variable=var)
			cb.grid(row=i, column=0, sticky="w", padx=(2, 4), pady=1)
			label, text = ZH.get(short, (short, docs.get("CONFIG_" + short, "")))
			lbl = ttk.Label(self.list, text=("%s（%s） %s" % (label, short, text)).strip(), anchor="w")
			lbl.grid(row=i, column=1, sticky="w", pady=1)
			self.vars[short] = var
			self.rows.append((short, cb, lbl))
		self._filter()
		self.dot.configure(text="%s：%d 项，默认开启 %d" % (board, len(self.rows), sum(v.get() for v in self.vars.values())))
		self.status.configure(text="就绪：勾选功能后按「① 构建镜像」")

	# ---------------------------------------------------------------- the steps

	def build(self):
		board = self.board.get()
		tool = self.toolchain.get().strip()
		if not tool or not os.path.isdir(tool):
			messagebox.showerror("构建", "先填「工具链」：arm-none-eabi-gcc 所在的 bin 目录")
			return
		changed = changed_switches({n: v.get() for n, v in self.vars.items()}, self.baseline)
		out = os.path.join(ROOT, "build", board)
		argv = make_argv(tool, "-j%d" % max(2, (os.cpu_count() or 4)), "BOARD=%s" % board,
			*changed, "BUILD=build/%s" % board)
		msg = "%s，改动 %d 项" % (board, len(changed)) if changed else "%s，默认配置" % board

		def bg():
			self.q.put(("status", "构建中…"))
			self.q.put(("log", "构建 %s：%s" % (msg, " ".join(argv))))
			self.proc = subprocess.Popen(argv, cwd=ROOT, env=make_env(tool), stdout=subprocess.PIPE,
				stderr=subprocess.STDOUT, text=True, bufsize=1, errors="replace")
			for line in self.proc.stdout:
				self.q.put(("log", line.rstrip("\n")))
			code = self.proc.wait()
			binp = os.path.join(out, "rfoundry_%s.bin" % board)
			if code == 0 and os.path.isfile(binp):
				self.q.put(("log", "镜像：build\\%s\\rfoundry_%s.bin，%s 字节" % (board, board, format(os.path.getsize(binp), ","))))
			self.q.put(("done", "构建完成" if code == 0 else "构建失败（退出码 %d）" % code))

		self._busy(True)
		threading.Thread(target=bg, daemon=True).start()

	def _script(self, name, text):
		path = os.path.join(os.environ.get("TEMP", ROOT), name)
		with open(path, "w", encoding="utf-8", newline="\r\n") as f:
			f.write(text)
		return path

	def _console(self, name, lines):
		"""The radio steps ask questions, so they get a console of their own"""
		path = self._script(name, "\r\n".join(lines) + "\r\n")
		subprocess.Popen(["cmd.exe", "/k", path], creationflags=CREATE_NEW_CONSOLE)

	def flash(self):
		board = self.board.get()
		binp = os.path.join(ROOT, "build", board, "rfoundry_%s.bin" % board)
		if not os.path.isfile(binp):
			messagebox.showerror("刷机", "先构建镜像：%s" % binp)
			return
		argv = ["python", "-m", "rfoundry", "flash", binp, "--board", board]
		stock = self.stock.get().strip()
		if self.first_install.get():
			if not stock or not os.path.isfile(stock):
				messagebox.showerror("刷机", "首次从原厂固件刷入：选一个原厂固件（它提供 codec 和 bootloader key）")
				return
			argv += ["--stock", stock]
			hint = "echo 刷机（首次，从原厂固件）：先关机，按住 PTT+SK1 再开机，屏幕不亮即进 bootloader，松手。"
		else:
			hint = "echo 刷机（更新）：电台正常开机、插 USB 线，什么都不用按，工具会让它自己进 loader。"
		self._console("rf-gui-flash.cmd", [
			"chcp 65001 >nul",
			"set PYTHONPATH=%s" % os.path.join(ROOT, "tools", "rfoundry"),
			"cd /d \"%s\"" % ROOT,
			hint,
			" ".join('"%s"' % a if " " in a else a for a in argv),
			"pause",
		])
		self._say("刷机窗口已打开（保留 codec，不需要按键进 bootloader）" if not self.first_install.get()
			else "刷机窗口已打开（从原厂固件刷入：按 PTT+SK1 进 bootloader，会写 codec）")

	def packs(self):
		pk = os.path.join(ROOT, "build", "pack")
		need = ["pack-a.bin", "pack-b.bin", "aux.bin"]
		missing = [n for n in need if not os.path.isfile(os.path.join(pk, n))]
		if missing:
			messagebox.showerror("中文包", "缺 %s：先 make BOARD=%s packs（需要 build\\cjk-inputs）" % (", ".join(missing), self.board.get()))
			return
		port = self.port.get().strip()
		if not port:
			messagebox.showerror("中文包", "填调试口，例如 COM5（设备管理器 > 端口）")
			return
		self._console("rf-gui-packs.cmd", [
			"chcp 65001 >nul",
			"cd /d \"%s\"" % ROOT,
			"echo 电台保持开机（不要进 bootloader），写 pack A / B / 反查表。",
			"python tools\\rfoundry_packs.py --port %s --a \"%s\" --b \"%s\" --c \"%s\"" % (
				port, os.path.join(pk, "pack-a.bin"), os.path.join(pk, "pack-b.bin"), os.path.join(pk, "aux.bin")),
			"pause",
		])
		self._say("中文包窗口已打开（电台保持开机）")


if __name__ == "__main__":
	if sys.platform != "win32":
		print("local-install-gui.py drives make, rfoundry and cmd.exe: it is for Windows", file=sys.stderr)
		sys.exit(2)
	try:		# pixel for pixel, so a 1120x680 window is 1120x680 on a scaled display
		import ctypes
		ctypes.windll.shcore.SetProcessDpiAwareness(2)
	except Exception:		# noqa: BLE001 - an older Windows: Tk's own scaling is fine
		pass
	App().mainloop()
