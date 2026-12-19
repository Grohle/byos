#!/bin/bash
# shot.sh RUN NAME: screendump of a running K4 VM via its HMP socket
R=$HOME/hiby/os-work/kernel44/runs/$1
~/hiby/venv/bin/python - "$R/mon.sock" "screendump $R/$2.ppm" <<"PY"
import socket,sys,time
s=socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.settimeout(3); time.sleep(0.3)
try: s.recv(65536)
except Exception: pass
s.sendall((sys.argv[2]+"\n").encode()); time.sleep(1.5)
PY
~/hiby/venv/bin/python -c "from PIL import Image; Image.open(\"$R/$2.ppm\").save(\"$R/$2.png\")" && md5sum "$R/$2.png"
