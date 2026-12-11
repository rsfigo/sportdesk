"""PC-Werte: CPU, RAM, Netz, Laufwerke, Uptime (psutil), Internet-Erreichbarkeit.

Windows: GPU (NVIDIA NVML), aktives Fenster (Win32), CPU-Temperatur nur mit LibreHardwareMonitor (WMI).
macOS:   GPU-Last (ioreg, Apple-Chip), aktive App (lsappinfo). Temperaturen gibt macOS ohne
         Administratorrechte nicht heraus -> "n. v."; VRAM gibt es nicht (gemeinsamer Speicher).
"""
import logging
import os
import platform
import re
import socket
import subprocess
import sys
import time

import psutil

from textutil import display_text

log = logging.getLogger("system")

WIN = sys.platform == "win32"
MAC = sys.platform == "darwin"

pynvml = None
if WIN:
    import ctypes
    import ctypes.wintypes as wt
    user32 = ctypes.windll.user32
    try:
        import pynvml
    except ImportError:   # pragma: no cover
        pynvml = None


def _run(*cmd, timeout=2):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout).stdout
    except (OSError, subprocess.SubprocessError):
        return ""


def _cpu_name():
    if MAC:
        return _run("sysctl", "-n", "machdep.cpu.brand_string").strip() or platform.processor()
    try:
        import winreg
        k = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0")
        return winreg.QueryValueEx(k, "ProcessorNameString")[0].strip()
    except OSError:
        return platform.processor()


class System:
    def __init__(self):
        psutil.cpu_percent(None)   # erster Aufruf liefert 0 - startet die Messung
        self.last_net = psutil.net_io_counters()
        self.last_t = time.monotonic()
        self.disks = []
        self.disks_at = 0
        self.inet = -1
        self.inet_at = 0
        self.gpu = None
        self.gpu_name = None
        self.cpu_name = display_text(_cpu_name(), 60)
        self.lhm = None
        self.lhm_at = 0
        self.sent_names = False
        if MAC:
            self.gpu_name = display_text(self.cpu_name + " GPU", 60) if self.cpu_name.startswith("Apple") else None
        if pynvml:
            try:
                pynvml.nvmlInit()
                self.gpu = pynvml.nvmlDeviceGetHandleByIndex(0)
                n = pynvml.nvmlDeviceGetName(self.gpu)
                self.gpu_name = display_text(n.decode() if isinstance(n, bytes) else n, 60)
            except Exception as e:
                log.info("Keine NVIDIA-GPU/NVML: %s", e)
                self.gpu = None

    # ---------- einzelne Werte ----------
    def _disks(self):
        if time.monotonic() - self.disks_at < 60 and self.disks:
            return self.disks
        out = []
        if MAC:
            self.disks = self._mac_disks()
            self.disks_at = time.monotonic()
            return self.disks
        for p in psutil.disk_partitions(all=False):
            if "fixed" not in p.opts and "rw" not in p.opts:
                continue
            try:
                u = psutil.disk_usage(p.mountpoint)
            except OSError:
                continue
            out.append([p.mountpoint.rstrip("\\"), round(u.used / 1e9, 1), round(u.total / 1e9, 1)])
        self.disks = out[:3]
        self.disks_at = time.monotonic()
        return self.disks

    @staticmethod
    def _mac_disks():
        """Interne Platte (APFS-Datenvolume) + externe Laufwerke unter /Volumes."""
        out = []
        try:
            u = psutil.disk_usage("/System/Volumes/Data")
            out.append(["Mac", round(u.used / 1e9, 1), round(u.total / 1e9, 1)])
        except OSError:
            pass
        for p in psutil.disk_partitions(all=False):
            mp = p.mountpoint
            if not mp.startswith("/Volumes/") or "rw" not in p.opts:
                continue
            try:
                u = psutil.disk_usage(mp)
            except OSError:
                continue
            out.append([display_text(os.path.basename(mp), 20), round(u.used / 1e9, 1), round(u.total / 1e9, 1)])
        return out[:3]

    def _internet(self):
        if time.monotonic() - self.inet_at < 30 and self.inet >= 0:
            return self.inet
        self.inet_at = time.monotonic()
        try:
            socket.create_connection(("1.1.1.1", 443), timeout=2).close()
            self.inet = 1
        except OSError:
            self.inet = 0
        return self.inet

    def _gpu(self):
        if MAC:
            # Apple-Chip: Auslastung steht ohne Admin-Rechte in den IOAccelerator-Statistiken
            m = re.search(r'"Device Utilization %"=(\d+)', _run("ioreg", "-r", "-d", "1", "-w", "0", "-c", "IOAccelerator"))
            return (int(m.group(1)) if m else -1), -1, -1, -1
        if not self.gpu:
            return -1, -1, -1, -1
        try:
            util = pynvml.nvmlDeviceGetUtilizationRates(self.gpu).gpu
            temp = pynvml.nvmlDeviceGetTemperature(self.gpu, pynvml.NVML_TEMPERATURE_GPU)
            mem = pynvml.nvmlDeviceGetMemoryInfo(self.gpu)
            return util, temp, mem.used / 1048576, mem.total / 1048576
        except Exception:
            return -1, -1, -1, -1

    def _cpu_temp(self):
        """CPU-Temperatur ueber LibreHardwareMonitor (falls installiert und gestartet)."""
        if not WIN:
            return -1
        now = time.monotonic()
        if self.lhm is None and now - self.lhm_at < 60:
            return -1
        try:
            if self.lhm is None:
                self.lhm_at = now
                import comtypes.client
                self.lhm = comtypes.client.CoGetObject(r"winmgmts:root\LibreHardwareMonitor")
            best = -1
            for s in self.lhm.ExecQuery("SELECT Name, Value FROM Sensor WHERE SensorType='Temperature'"):
                name = str(s.Name)
                if "CPU Package" in name or "Core Average" in name or (best < 0 and "CPU" in name):
                    best = float(s.Value)
                    if "Package" in name:
                        break
            return round(best, 1)
        except Exception:
            self.lhm = None
            return -1

    @staticmethod
    def _window():
        if MAC:
            # aktive App; Fenstertitel braeuchte die Bedienungshilfen-Freigabe -> bewusst nur der App-Name
            asn = _run("lsappinfo", "front").strip()
            m = re.search(r'"(?:LS)?DisplayName"="([^"]*)"', _run("lsappinfo", "info", "-only", "name", asn)) if asn else None
            name = display_text(m.group(1), 40) if m else ""
            return name, name
        hwnd = user32.GetForegroundWindow()
        if not hwnd:
            return "", ""
        n = user32.GetWindowTextLengthW(hwnd)
        b = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, b, n + 1)
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        proc = ""
        try:
            proc = psutil.Process(pid.value).name()
            if proc.lower().endswith(".exe"):
                proc = proc[:-4]
        except (psutil.Error, ValueError):
            pass
        return display_text(b.value, 120), display_text(proc, 40)

    # ---------- alles zusammen ----------
    def snapshot(self):
        now = time.monotonic()
        net = psutil.net_io_counters()
        dt = max(0.5, now - self.last_t)
        down = (net.bytes_recv - self.last_net.bytes_recv) / dt
        up = (net.bytes_sent - self.last_net.bytes_sent) / dt
        self.last_net, self.last_t = net, now
        vm = psutil.virtual_memory()
        gu, gt, vu, vt = self._gpu()
        win, proc = self._window()
        msg = {
            "t": "sys",
            "cpu": round(psutil.cpu_percent(None), 1),
            "ct": self._cpu_temp(),
            "gpu": gu, "gt": gt, "vu": round(vu), "vt": round(vt),
            "ru": round(vm.used / 1073741824, 1), "rt": round(vm.total / 1073741824, 1),
            "dn": round(max(0, down)), "upl": round(max(0, up)),
            "dk": self._disks(),
            "win": win, "proc": proc,
            "upt": int(time.time() - psutil.boot_time()),
            "inet": self._internet(),
        }
        if not self.sent_names:
            msg["gpun"] = self.gpu_name or ""
            msg["cpun"] = self.cpu_name
        return msg
