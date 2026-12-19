#!/bin/bash
# hpk_test.sh - pruebas en PC del instalador .hpk (raiz temporal; no toca el aparato)
#   bash tests/hpk_test.sh
# 1. instalador actual (contrato 0.2.0) contra los paquetes de tests/mkpkgs.py, un hola.hpk real
#    (ELF MIPS) y, si esta construido, el paquete de servicio out/apps/org.byos.onlinemusic.yt-*.hpk
# 2. el instalador de un shell 0.1.0 (src/hpk.inc.c y hpk.h del commit HPK_OLD_REF, por defecto
#    ef688cc, el ultimo antes de la clave provides): debe rechazar los paquetes de servicio con
#    "necesita una version mas nueva" y seguir instalando los suyos
# 3. tools/hpk.py verify: acepta good_* y los paquetes reales, rechaza bad_*
# 4. los paquetes de antes (hola, navegador) siguen construyendose y verificandose con tools/hpk.py
# Necesita gcc, python3 y ~/hiby/third (stb). Los pasos 2 y 4 se saltan si git no puede leer el
# commit (HPK_OLD_SRC=<carpeta con hpk.inc.c y hpk.h de entonces> lo evita) o si faltan las carpetas
# de montaje ~/hiby/build/apps/<app> (las deja tools/wsl/zbuild_app.sh).
set -e
H=$(cd "$(dirname "$0")/.." && pwd)
T=${HPK_TEST_DIR:-/tmp/hpk_t_$$}
PY=$HOME/hiby/venv/bin/python; [ -x "$PY" ] || PY=python3
OLD_REF=${HPK_OLD_REF:-ef688cc}
ST=$HOME/hiby/build/apps
rm -rf "$T"; mkdir -p "$T/pk" "$T/root" "$T/root_old" "$T/old" "$T/re"
trap 'rm -rf "$T"' EXIT
fail=0

python3 "$H/tests/mkpkgs.py" "$T/pk" "$H/apps/hola/icon.png"

# un hola.hpk real: el de out/apps, o montado ahora desde la carpeta de montaje
HOLA=
for f in "$H"/out/apps/hola.hpk "$H"/out/apps/org.hibymod.hola-*.hpk; do [ -f "$f" ] && HOLA=$f; done
if [ -z "$HOLA" ] && [ -f "$ST/hola/bin/hola" ]; then
  cp -r "$ST/hola" "$T/re/hola0"
  "$PY" "$H/tools/hpk.py" build "$T/re/hola0" -o "$T/re/hola0.hpk" >/dev/null && HOLA=$T/re/hola0.hpk
fi
[ -n "$HOLA" ] || { echo "ERROR: no hay hola.hpk (out/apps) ni $ST/hola: ejecuta tools/wsl/zbuild_app.sh"; exit 1; }
cp "$HOLA" "$T/pk/hola.hpk"
REAL=
for f in "$H"/out/apps/org.byos.onlinemusic.yt-*.hpk; do [ -f "$f" ] && REAL=$f; done
[ -n "$REAL" ] && cp "$REAL" "$T/pk/$(basename "$REAL")" || echo "AVISO: sin out/apps/org.byos.onlinemusic.yt-*.hpk (tools/wsl/zbuild_omusic_yt.sh): se salta el paquete real"

CF="-O1 -g -Wall -Wextra -Wno-unused-function -Wno-sign-compare -fsanitize=address,undefined"
echo "=== 1. instalador actual"
gcc $CF -I"$H/src" -I"$HOME/hiby/third" -o "$T/hpk_test" "$H/tests/hpk_test.c" -lm
"$T/hpk_test" "$T/pk" "$T/root" hola.hpk ${REAL:+"$T/pk/$(basename "$REAL")"} || fail=1
mkdir -p "$H/out/apps"; cp "$T/root/iconos.png" "$H/out/apps/test_iconos.png"

echo "=== 2. instalador de un shell 0.1.0 ($OLD_REF)"
if [ -n "$HPK_OLD_SRC" ]; then cp "$HPK_OLD_SRC/hpk.inc.c" "$HPK_OLD_SRC/hpk.h" "$T/old/"; fi
if [ -n "$HPK_OLD_SRC" ] || { git -C "$H" show "$OLD_REF:src/hpk.inc.c" > "$T/old/hpk.inc.c" 2>/dev/null && git -C "$H" show "$OLD_REF:src/hpk.h" > "$T/old/hpk.h" 2>/dev/null; }; then
  gcc $CF -DHPK_OLD_SHELL -I"$T/old" -I"$H/src" -I"$HOME/hiby/third" -o "$T/hpk_test_old" "$H/tests/hpk_test.c" -lm
  "$T/hpk_test_old" "$T/pk" "$T/root_old" hola.hpk ${REAL:+"$T/pk/$(basename "$REAL")"} || fail=1
else
  echo "AVISO: no se pudo leer $OLD_REF con git (en un worktree de Windows, saca los dos ficheros con"
  echo "       'git show $OLD_REF:src/hpk.inc.c' y 'git show $OLD_REF:src/hpk.h' a una carpeta y pasala en HPK_OLD_SRC): se salta"
fi

echo "=== 3. hpk.py verify (debe aceptar good_* y los reales, rechazar bad_*)"
ok=0; bad=0
for f in "$T"/pk/*.hpk; do
  b=$(basename "$f")
  if "$PY" "$H/tools/hpk.py" verify "$f" >/dev/null 2>"$T/err"; then r=ok; else r=fail; fi
  case $b in bad_*) [ $r = fail ] && ok=$((ok+1)) || { bad=$((bad+1)); echo "  hpk.py acepto $b"; } ;;
             *) [ $r = ok ] && ok=$((ok+1)) || { bad=$((bad+1)); echo "  hpk.py rechazo $b: $(cat "$T/err")"; } ;; esac
done
echo "hpk.py: $ok coinciden, $bad discrepan"
[ $bad = 0 ] || fail=1

echo "=== 4. los paquetes de antes con el hpk.py de ahora"
for a in hola navegador; do
  if [ -f "$ST/$a/manifest.ini" ]; then
    cp -r "$ST/$a" "$T/re/$a"                       # copia: no se toca la carpeta de montaje
    [ -f "$H/apps/$a/manifest.ini" ] && cp "$H/apps/$a/manifest.ini" "$T/re/$a/manifest.ini"   # el manifest del repositorio
    if "$PY" "$H/tools/hpk.py" build "$T/re/$a" -o "$T/re/$a.hpk" >"$T/err" 2>&1 && "$PY" "$H/tools/hpk.py" verify "$T/re/$a.hpk" >>"$T/err" 2>&1; then
      echo "  $a: construido y verificado (min_hibymod $(sed -n 's/^min_hibymod=//p' "$T/re/$a/manifest.ini" | tr -d '\r'))"
    else
      echo "  $a: FALLO"; sed 's/^/    /' "$T/err"; fail=1
    fi
  else
    echo "  $a: sin carpeta de montaje ($ST/$a), se salta"
  fi
done
[ $fail = 0 ] && echo "hpk_test.sh: todo correcto" || echo "hpk_test.sh: HAY FALLOS"
exit $fail
