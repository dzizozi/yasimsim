# Screen capture of a window's rectangle (what the user actually sees, desktop included). Usage: grabwin.py <class> <out.png> [margin]
import ctypes, sys
from ctypes import wintypes
from PIL import ImageGrab
u32 = ctypes.windll.user32; u32.SetProcessDPIAware()
hwnd = u32.FindWindowW(sys.argv[1], None)
if not hwnd: sys.exit("window not found")
u32.SetForegroundWindow(hwnd)
r = wintypes.RECT(); u32.GetWindowRect(hwnd, ctypes.byref(r)); m = int(sys.argv[3]) if len(sys.argv) > 3 else 40
ImageGrab.grab(bbox=(r.left - m, r.top - m, r.right + m, r.bottom + m), all_screens=True).save(sys.argv[2])
print(r.left, r.top, r.right, r.bottom)
