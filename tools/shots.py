# Renders README screenshots of the app UI (browser preview with example data) in ar/fr/en.
import os, subprocess, tempfile
E = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "images"); os.makedirs(OUT, exist_ok=True)
UI = "file:///" + os.path.join(ROOT, "app", "ui", "index.html").replace("\\", "/")
for L in ("ar", "fr", "en"):
    for name, h in (("status", f"status-{L}"), ("devices", f"devices-{L}"), ("watch", f"watch-{L}-qr"), ("pair", f"pair-{L}-code"), ("general", f"general-{L}")):
        prof = tempfile.mkdtemp(prefix="edshot")
        dst = os.path.join(OUT, f"{L}-{name}.png")
        subprocess.run([E, "--headless=new", "--disable-gpu", f"--user-data-dir={prof}", "--window-size=700,580",
                        "--force-device-scale-factor=1.5", "--virtual-time-budget=5000", f"--screenshot={dst}", f"{UI}?shot#{h}"],
                       capture_output=True, timeout=90)
        print(dst, os.path.exists(dst))
