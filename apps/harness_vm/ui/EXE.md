# ByOS Bench – ejecutable independiente (Windows)

`byos-bench.exe` es un ejecutable de consola para Windows que lleva dentro la web
UI, `bench.py` y `nand_image.py`. Al arrancarlo desde la terminal levanta el
backend ByOS Bench dentro de WSL (donde viven QEMU X1600 y los volcados del
usuario), sirve la UI en `http://localhost:8790/` y expone la misma API HTTP a
agentes y desarrolladores.

## Requisitos (en la distribución WSL, por defecto `Ubuntu`)

- Python 3 (`python3`) y `squashfs-tools` (`unsquashfs`/`mksquashfs`).
- Harness construido en `~/hiby/vm`:
  - `~/hiby/vm/x1600/qemu-system-mipsel` (`build_qemu_x1600.sh`)
  - `~/hiby/vm/qemu-deps`
  - `~/hiby/vm/run_vm.sh` (modo Malta L1)
- Volcados propios del usuario, fuera del repo:
  - `~/hiby/orig/r3ii_2025.upt`, `~/hiby/orig/r1.upt`
  - `~/hiby/bootloader/mtd0_uboot.bin` (SPL X1600; el de R3 II sirve también para R1)
- Nada de firmware se incluye en el `.exe`.

Comprueba todo desde PowerShell/CMD:

```powershell
byos-bench.exe check
```

## Arrancar el banco desde terminal

```powershell
# modo interactivo: web UI + API HTTP hasta Ctrl+C
byos-bench.exe serve --port 8790

# con modelo y arranque automático usando los dumps locales de WSL (~/hiby/...)
byos-bench.exe serve --port 8790 --model r1 --autostart

# subiendo firmware/mtd0 desde Windows (o desde una ruta WSL) y arrancando
byos-bench.exe serve --port 8790 --model r1 `
  --firmware C:\dumps\r1.upt --uboot C:\dumps\mtd0_uboot.bin --autostart

# abrir además el navegador
byos-bench.exe serve --port 8790 --browser
```

- Web UI: `http://localhost:8790/`
- API: `http://127.0.0.1:8790/api/state`
- `--distro Nombre` fuerza una distro WSL concreta; `--vm ~/hiby/vm` cambia el
  directorio del harness; `--host` cambia la interfaz de escucha en WSL.
- Ctrl+C detiene el servidor y la VM que haya lanzado Bench.

## CLI para agentes y devs

Todas las órdenes siguientes hablan con el servidor que ya esté escuchando en
`--port` (por defecto 8790):

```powershell
byos-bench.exe status --port 8790 [--json]
byos-bench.exe models --port 8790

byos-bench.exe start --port 8790 --model r1
byos-bench.exe stop  --port 8790

byos-bench.exe frame --port 8790 --out screen.png
byos-bench.exe snapshot --port 8790 --out shot.png
byos-bench.exe serial --port 8790 --tail 20000

byos-bench.exe input tap 240 395 --port 8790
byos-bench.exe input swipe --x1 240 --y1 600 --x2 240 --y2 150 --port 8790
byos-bench.exe input key POWER --mode click --port 8790
byos-bench.exe input hold POWER --ms 1800 --port 8790
byos-bench.exe battery 42 --charging --port 8790

# cualquier endpoint de la API
byos-bench.exe api GET /api/state --port 8790
byos-bench.exe api POST /api/input '{"type":"tap","x":160,"y":273}' --port 8790
byos-bench.exe api POST /api/select '{"model":"r1"}' --port 8790
```

## API HTTP (para agentes)

Con el servidor levantado, cualquier agente puede usar `curl`/`http`/Python
contra `http://127.0.0.1:8790`:

| Método | Ruta | Uso |
|---|---|---|
| GET | `/api/state` | estado VM/modelo/batería/ficheros |
| GET | `/api/frame` | pantalla actual PNG |
| GET | `/api/serial?tail=N` | log serie |
| POST | `/api/select` | `{"model":"r1"}` etc. |
| POST | `/api/upload?kind=firmware&name=r1.upt` | subir `.upt`/`mtd0` (binario) |
| POST | `/api/start` / `/api/stop` | arrancar / parar VM |
| POST | `/api/input` | `{"type":"tap","x":240,"y":395}` |
| POST | `/api/battery` | `{"percent":42,"charging":true}` |
| POST | `/api/snapshot` | guardar snapshot en logs del banco |
| POST | `/api/sh` | shell invitado (solo Malta L1) |

Ejemplo rápido de sesión completa:

```powershell
Start-Process byos-bench.exe -ArgumentList "serve","--port","8790","--model","r1","--autostart"
byos-bench.exe status --port 8790
byos-bench.exe input tap 240 395 --port 8790
byos-bench.exe snapshot --port 8790 --out r1-menu.png
byos-bench.exe stop --port 8790
```

## Recompilar el `.exe`

En Windows, con Python y PyInstaller (`pip install pyinstaller`):

```powershell
powershell -ExecutionPolicy Bypass -File apps\harness_vm\ui\build_exe.ps1
```

Genera `apps\harness_vm\ui\dist\byos-bench.exe`. El `.exe` es un onefile de
PyInstaller que extrae el backend a `%TEMP%\_MEI...` y lo ejecuta con
`wsl.exe -- python3 ...`; por eso WSL debe seguir disponible en la máquina.

## Nota sobre Windows Defender / antivirus

PyInstaller `--onefile` a veces se detecta como falso positivo (`Trojan.Loader`)
por el cargador que se autoextrae en `%TEMP%\_MEI...`. El ejecutable no ejecuta
nada más que `wsl.exe -- python3 <payload interno>`; si Defender lo pone en
cuarentena, restáuralo y añade el `.exe` (o su carpeta `dist`) a exclusiones.

## Notas para R1 / R3 II

- R1 puede usarse teniendo sólo `r1.upt`: Bench acepta el `mtd0` X1600 del R3 II
  como **SPL X1600 compatible** si no hay uno específico de R1.
- X1600: táctil (CST816S/GT9xx), POWER, batería simulada AXP2101+CW2015 y captura
  de pantalla están soportados.
- Malta L1: shell de invitado, input táctil/teclas, kernel propio y perfiles de
  memoria.
- Límites actuales: radio Wi-Fi/BT y audio PCM/I2S reales no estão modelados;
  el toggle Bluetooth y la UI de códecs sí se ven en la pantalla stock.
