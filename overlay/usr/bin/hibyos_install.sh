#!/bin/sh
# HIBYOS_SYS_REV=7
# ByOS: instala/actualiza en /usr/data/hibymod el payload de la SD (ByOS/payload).
# El rootfs no tiene sitio: shell, binarios, libreria de pantalla y tema viven en la
# particion de datos (UBIFS, sobrevive al flasheo). Ver docs/INSTALLER.md.
#
#   hibyos_install.sh boot      antes del reproductor (hiby_player.sh). Sin nada que hacer
#                               no espera a la SD; solo la espera (como mucho $WAIT s) si
#                               ByOS aun no esta instalado.
#   hibyos_install.sh late      desde S95hibymod con la SD ya montada. Sale con 0 si ha
#                               instalado (el que llama reinicia), 1 si no habia nada que hacer.
#   hibyos_install.sh install   a mano (ADB): instala aunque la version sea la misma.
#   hibyos_install.sh status    versiones instalada y de la SD
#   hibyos_install.sh verify    compara lo instalado con el payload de la SD (no cambia nada):
#                               0 todo coincide, 1 hay ficheros distintos, 2 no se puede comprobar
#   hibyos_install.sh sysok NOMBRE  0 si /usr/data/hibymod/sys/NOMBRE es un sustituto valido
#                               de ese script del rootfs (ver "sustitutos" abajo, docs/OTA.md)
#
# Garantias: verifica el MANIFEST.md5 antes de tocar nada; cada fichero se copia a .new,
# se compara y se renombra (los binarios en uso no se rompen); payload_version se escribe
# lo ultimo (una instalacion cortada se repite); el estado del usuario (launcher.conf,
# wall_custom.raw, power.conf, audio.conf, apps/, appdata/, archivos/, fondos/, espejo del
# inicio...) no esta en el payload y no se toca; la base de datos de musica tampoco.
# Rutas reemplazables con HIBYOS_* solo para la simulacion en el PC (tools/simtest_install.sh).
#
# Files that are an edited copy of a file of the official firmware (screen layouts) are not
# in the payload: derive/ holds only our changes and the file is rebuilt here from the copy
# in the player's own firmware, then checked against its SHA-256 (see "derived files" below
# and docs/INSTALLER.md).
#
# Players (rev 5; rev 6 adds boot health, the user.ini guard and stock mode, the last two R3 II
# only: UI_GUARD, STOCK_MODE; rev 7 starts the ByOS kernel from RAM at "boot" when
# kernel/byoskernel.sh is installed, os/kernel44/ramboot): the HiBy R3 II (2025) and the HiBy R1. The player is read from
# /usr/share/web/hostname ("R1" = HiBy R1; anything else, or no file = R3 II (2025), the only player
# before the R1 port); HIBYOS_MODEL (r3ii_2025 | r1) overrides it for the PC tests. Each player has
# its own payload folder on the card: ByOS/payload (R3 II) and ByOS/payload-r1 (R1), so that an
# installer that predates the R1 port (it only knows ByOS/payload) never meets an R1 payload. A
# payload names its player in its MODEL file (no MODEL = r3ii_2025, as every payload before the R1
# port) and one for another player is refused before anything is changed. On the R1 the ByOS
# theme and the home mirror live in theme2 (its dark theme; it has no theme3): HOMETH below.

HM=${HIBYOS_HM:-/usr/data/hibymod}
DATA=${HIBYOS_DATA:-/usr/data}
SDM=${HIBYOS_SD:-/usr/data/mnt/sd_0}
SD_RE=${HIBYOS_SD_RE:-" (/usr)?/data/mnt/sd_0 "}
RES=${HIBYOS_RES:-/usr/resource}
MOUNTS=${HIBYOS_MOUNTS:-/proc/mounts}
ROOTFS=${HIBYOS_ROOTFS:-/}
TMPD=${HIBYOS_TMP:-/tmp/hibymod}
WAIT=${HIBYOS_WAIT:-15}
FLAGS=${HIBYOS_FLAGS:-/data}
SYSD=$HM/sys
ROOTBIN=${HIBYOS_ROOTBIN:-/usr/bin}
WEBHOST=${HIBYOS_WEBHOST:-/usr/share/web/hostname}

MODEL=$HIBYOS_MODEL
if [ -z "$MODEL" ]; then
    case "$(cat $WEBHOST 2>/dev/null | tr -d '\r\n\t ')" in R1) MODEL=r1 ;; *) MODEL=r3ii_2025 ;; esac
fi
# per player: payload folder, theme folders of /usr/resource, the one that must exist, the theme
# folder of the home screen and its mirror picture, the value of the dark theme in user.ini
# (see dark_theme), and two R3 II-only parts:
#   UI_GUARD    the user.ini guard (userini_guard): it knows the R3 II's settings format only
#               (hiby_player v1.3: 0xad0 bytes, version 0x0134fe6e). The R1 V2.0 player has
#               another struct (fields past 0x111c), the shell never keeps a copy of it
#               (src/health.inc.c), so there is nothing to put back: off.
#   STOCK_MODE  HiBy's light theme kept when the user picks it (state/theme_light) and the
#               theme2 bind mounts that make it usable under ByOS (stock_binds). On the R3 II
#               theme2 is the light theme; on the R1 theme2 is the DARK theme ByOS lives in
#               (theme1 is its light one), so those mounts would hit ByOS's own theme: off,
#               the R1 keeps the dark theme forced at every start (dark_theme), as before.
case "$MODEL" in
  r3ii_2025)
    PL=$SDM/ByOS/payload
    ALLSUBS="layout/theme2 layout/theme3 litegui/theme2 litegui/theme3"
    STOCK_REQ=layout/theme3
    HOMETH=theme3
    MIRROR_PNG=litegui/theme3/launcher/mirror.png
    DARK=2
    UI_GUARD=1
    STOCK_MODE=1 ;;
  r1)
    PL=$SDM/ByOS/payload-r1
    ALLSUBS="layout/theme2 litegui/theme2"
    STOCK_REQ=layout/theme2
    HOMETH=theme2
    MIRROR_PNG=litegui/theme2/launcher/mirror.png
    DARK=1
    UI_GUARD=0
    STOCK_MODE=0 ;;
  *) echo "hibyos_install.sh: unknown player '$MODEL' (r3ii_2025 or r1)" >&2; exit 1 ;;
esac
LOG=$SDM/ByOS/install.log
TH=$HM/theme
PRISTINE=$TMPD/rootfs_ro
DRV=$TMPD/derive

sd_ok() { grep -qE "$SD_RE" $MOUNTS 2>/dev/null; }

# The project was called HiByOS: its SD folder becomes ByOS. Entries that already exist in
# ByOS win; an old payload or cache is dropped (rebuilt), anything else is left in HiByOS.
sd_migrate() {
    O=$SDM/HiByOS
    [ -d $O ] || return 0
    if [ ! -e $SDM/ByOS ]; then mv $O $SDM/ByOS 2>/dev/null; return 0; fi
    for e in $O/* $O/.[!.]*; do
        [ -e "$e" ] || continue
        b=${e##*/}
        if [ ! -e "$SDM/ByOS/$b" ]; then mv "$e" "$SDM/ByOS/$b"
        else case $b in payload|cache|install.log|ota) rm -rf "$e";; esac
        fi
    done
    rmdir $O 2>/dev/null
    return 0
}

# ------------------------------------------------------------------ sustitutos (sys/)
# Los scripts del rootfs solo cambian reflasheando. Con las actualizaciones por Internet
# (docs/OTA.md) el payload puede traer una version nueva en sys/<nombre>; el script del
# rootfs la usa solo si: no es modo seguro, no hay $FLAGS/.hibymod_nosys, hay menos de 2
# arranques fallidos seguidos, y su sha256 es el de sys/MANIFEST.sha256 (que viene en el mismo
# payload verificado), y su revision (linea "# HIBYOS_SYS_REV=N") es mayor que la del rootfs:
# un payload viejo nunca sustituye a un firmware mas nuevo. Si no: el del rootfs.
sys_rev() { r=$(sed -n 's/^# HIBYOS_SYS_REV=\([0-9][0-9]*\).*/\1/p' "$1" 2>/dev/null | head -n 1); echo ${r:-0}; }
sys_ok()
{
    [ -z "$HIBYOS_NO_OVERRIDE" ] || return 1
    if [ -f $FLAGS/.hibymod_safe ] || [ -f $FLAGS/.hibymod_nosys ]; then return 1; fi
    bf=$(cat $FLAGS/.hibymod_bootfail 2>/dev/null)
    case "$bf" in ''|*[!0-9]*) bf=0 ;; esac
    [ $bf -lt 2 ] || return 1
    [ -f "$SYSD/$1" ] && [ -f $SYSD/MANIFEST.sha256 ] || return 1
    want=$(awk -v n="$1" '$2 == n { print $1; exit }' $SYSD/MANIFEST.sha256 2>/dev/null)
    [ ${#want} = 64 ] || return 1
    [ "$(sha256sum < "$SYSD/$1" 2>/dev/null | cut -d' ' -f1)" = "$want" ] || return 1
    [ "$(sys_rev "$SYSD/$1")" -gt "$(sys_rev "$ROOTBIN/$1")" ]
}
# este mismo script: si hay uno mas nuevo y valido instalado, se usa ese
case "$1" in
  boot|late|install)
    if [ "$HIBYOS_SELF" != sys ] && sys_ok hibyos_install.sh; then
        export HIBYOS_SELF=sys
        exec /bin/sh $SYSD/hibyos_install.sh "$@"
    fi ;;
esac

log()
{
    m="$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null) $*"
    [ -t 1 ] && echo "$*"
    mkdir -p $TMPD 2>/dev/null; echo "$m" >> $TMPD/install.txt 2>/dev/null
    sd_ok && [ -d $SDM/ByOS ] && echo "$m" >> $LOG 2>/dev/null   # sin SD: el punto de montaje vacio es la memoria interna
}

ver_of() { [ -f "$1" ] && head -n 1 "$1" 2>/dev/null | tr -d '\r\n\t '; }
installed_ver() { ver_of $HM/payload_version; }
sd_ver() { ver_of $PL/VERSION; }
# the player a payload is for (MODEL file; none = r3ii_2025)
pl_model() { m=$(ver_of $PL/MODEL); echo ${m:-r3ii_2025}; }

nfiles() { find "$1" -type f 2>/dev/null | wc -l; }
mounted() { grep -q " $1 " $MOUNTS 2>/dev/null; }

# copia atomica: origen destino [modo]. No reescribe lo que ya es identico (ahorra flash).
put()
{
    if [ -f "$2" ] && cmp -s "$1" "$2"; then
        [ -z "$3" ] || chmod $3 "$2"
        return 0
    fi
    mkdir -p "$(dirname "$2")" || return 1
    if cp "$1" "$2.new" && cmp -s "$1" "$2.new" && { [ -z "$3" ] || chmod $3 "$2.new"; } && mv -f "$2.new" "$2"; then
        return 0
    fi
    rm -f "$2.new"
    return 1
}

# ------------------------------------------------------------------ tema de fabrica
# Copia limpia de /usr/resource: si el tema ya esta montado encima (instalacion "late" o a
# mano), se lee por un montaje bind de / (no recursivo: sin los montajes de encima).
STOCK=
stock_open()
{
    STOCK=$RES
    for s in $ALLSUBS; do
        mounted $RES/$s || continue
        mkdir -p $PRISTINE && mount -o bind $ROOTFS $PRISTINE || { log "ERROR: no puedo leer el tema de fabrica"; return 1; }
        STOCK=$PRISTINE/${RES#/}
        break
    done
    [ -d $STOCK/$STOCK_REQ ] || { log "ERROR: falta $STOCK/$STOCK_REQ"; return 1; }
}
stock_close() { [ "$STOCK" = "$RES" ] || umount $PRISTINE 2>/dev/null; STOCK=; }

# completa $TH/<sub> con lo que falte de fabrica (sin pisar lo que haya)
fill_missing()
{
    (cd $STOCK/$1 && find . -type f) | while read -r f; do
        [ -e "$TH/$1/$f" ] && continue
        mkdir -p "$(dirname "$TH/$1/$f")" && cp -p "$STOCK/$1/$f" "$TH/$1/$f" || exit 1
    done
}

# $TH/<sub> = copia completa de fabrica (marca .hibyos_complete cuando se ha comprobado)
theme_base()
{
    d=$TH/$1
    [ -f $d/.hibyos_complete ] && return 0
    if [ ! -d $d ]; then
        mkdir -p $d && cp -a $STOCK/$1/. $d/ || return 1
    else
        fill_missing $1 || return 1
    fi
    [ "$(nfiles $d)" -ge "$(nfiles $STOCK/$1)" ] || return 1
    touch $d/.hibyos_complete
}

# Un $TH/<sub> incompleto que no es del payload (p. ej. theme2 con solo nuestros ficheros)
# taparia entero el de fabrica al montarlo: se quita. Barato si ya esta comprobado.
clean_partial()
{
    for s in $ALLSUBS; do
        d=$TH/$s
        [ -d $d ] && [ ! -f $d/.hibyos_complete ] || continue
        mounted $RES/$s && continue
        [ -d $RES/$s ] || continue
        if [ "$(nfiles $d)" -ge "$(nfiles $RES/$s)" ]; then
            touch $d/.hibyos_complete
        else
            case " $(cat $HM/payload_subs 2>/dev/null) " in
                *" $s "*) continue ;;          # del payload: lo completa la instalacion
            esac
            rm -rf $d && log "tema: $s incompleto, quitado (se usa el de fabrica)"
        fi
    done
}

# ------------------------------------------------------------------ inicio espejo
# El inicio de fabrica pasa a ser un espejo del launcher cuando hibyshell ha generado
# launcher/mirror.png (en el primer arranque aun no existe: se queda el inicio normal).
# MIRROR_PNG (arriba, por reproductor): vacio = sin inicio espejo.
mirror_apply()
{
    [ -n "$MIRROR_PNG" ] && [ -f $TH/$MIRROR_PNG ] && [ -d $HM/payload_mirror ] || return 0
    (cd $HM/payload_mirror && find . -type f) | while read -r f; do
        put "$HM/payload_mirror/$f" "$TH/$f" || exit 1
    done || return 1
    touch $HM/mirror_on
    log "inicio espejo activado"
}

# ------------------------------------------------------------------ derived files (derive/)
# The payload carries no text of the official firmware. A file that is an edited copy of an
# official one comes as a recipe: derive/INDEX has one line per accepted starting file
#     <req|opt> <payload path> <sha256 of the result> <base> <sha256 of the base> <strip> <id>
# where <base> is a path inside the firmware (usr/resource/... or usr/bin/...), <strip> = 1
# removes every CR from it first, and derive/<id>.ops lists the pieces of the result:
#     c <offset> <length>   bytes of the base      a <offset> <length>   bytes of derive/<id>.add
# (<id> "-" = the base already is the result). The first line whose base has the stated
# SHA-256 is used, and the result must have the stated SHA-256 or it is thrown away.
# Nothing is written outside $DRV here. A "req" file that cannot be built stops the
# installation before anything is changed; an "opt" one is skipped and logged, and the
# firmware's own file stays in use.
sha_of() { sha256sum < "$1" 2>/dev/null | cut -d' ' -f1; }
src_of() { if [ -f "$DRV/files/$1" ]; then echo "$DRV/files/$1"; else echo "$PL/$1"; fi; }
drv_base()
{
    case "$1" in
        usr/resource/*) echo "$STOCK/${1#usr/resource/}" ;;
        usr/bin/*)      echo "$ROOTBIN/${1#usr/bin/}" ;;
        *)              echo "" ;;
    esac
}

# base strip id sha256 -> $DRV/out.tmp (0 only if it has that sha256)
derive_one()
{
    if [ "$3" = - ]; then
        cp "$1" $DRV/out.tmp && [ "$(sha_of $DRV/out.tmp)" = "$4" ]
        return $?
    fi
    ops=$PL/derive/$3.ops; add=$PL/derive/$3.add
    [ -f $ops ] && [ -f $add ] || return 1
    src=$1
    if [ "$2" = 1 ]; then
        tr -d '\r' < "$1" > $DRV/base.tmp || return 1
        src=$DRV/base.tmp
    fi
    # whole files in memory (they are small texts with no byte 1), pieces by position
    LC_ALL=C awk -v B="$src" -v A="$add" '
        BEGIN { RS = "\001"; getline b < B; getline a < A; RS = "\n" }
        $1 == "c" { printf "%s", substr(b, $2 + 1, $3) }
        $1 == "a" { printf "%s", substr(a, $2 + 1, $3) }' $ops > $DRV/out.tmp 2>/dev/null
    [ "$(sha_of $DRV/out.tmp)" = "$4" ] && return 0
    # same thing byte by byte with dd (slow; only if this awk did not do it right)
    while read -r k o n; do
        case "$k" in
            c) dd if="$src" bs=1 skip=$o count=$n 2>/dev/null ;;
            a) dd if="$add" bs=1 skip=$o count=$n 2>/dev/null ;;
        esac
    done < $ops > $DRV/out.tmp
    [ "$(sha_of $DRV/out.tmp)" = "$4" ]
}

# builds every derived file in $DRV/files/<payload path>; $DRV/list = their MANIFEST-like lines
derive_prepare()
{
    rm -rf $DRV; mkdir -p $DRV/files || return 1
    : > $DRV/list; : > $DRV/seen
    [ -f $PL/derive/INDEX ] || return 0
    while read -r kind dest want base bsum strip id rest; do
        case "$kind" in req|opt) ;; *) continue ;; esac
        [ -n "$id" ] && [ -n "$(dest_of "$dest")" ] || continue
        case "$dest $base $id" in *..*) continue ;; esac
        [ -f "$PL/$dest" ] || [ -f "$DRV/files/$dest" ] && continue
        b=$(drv_base "$base")
        [ -n "$b" ] && [ -f "$b" ] && [ "$(sha_of "$b")" = "$bsum" ] || continue
        if derive_one "$b" "$strip" "$id" "$want" && mkdir -p "$(dirname "$DRV/files/$dest")" && mv -f $DRV/out.tmp "$DRV/files/$dest"; then
            echo "derived  $dest" >> $DRV/list
        else
            log "derive: $dest: recipe $id did not give the expected file"
        fi
    done < $PL/derive/INDEX
    # what no line could build: the copy already installed if it is the right one; if not,
    # "req" stops the installation and "opt" is left out
    bad=0
    while read -r kind dest want rest; do
        case "$kind" in req|opt) ;; *) continue ;; esac
        d=$(dest_of "$dest"); [ -n "$d" ] || continue
        case "$dest" in *..*) continue ;; esac
        [ -f "$PL/$dest" ] || [ -f "$DRV/files/$dest" ] && continue
        grep -qxF "$dest" $DRV/seen && continue
        echo "$dest" >> $DRV/seen
        if [ -f "$HM/$d" ] && [ "$(sha_of "$HM/$d")" = "$want" ] && mkdir -p "$(dirname "$DRV/files/$dest")" && cp "$HM/$d" "$DRV/files/$dest"; then
            echo "derived  $dest" >> $DRV/list
            log "derive: $dest: firmware file not recognised, the copy already installed is kept"
        elif [ "$kind" = req ]; then
            log "ERROR: derive: $dest cannot be built: the file of this firmware is not a known version"
            bad=1
        else
            log "derive: $dest skipped: the file of this firmware is not a known version (the firmware's own file stays in use)"
        fi
    done < $PL/derive/INDEX
    rm -f $DRV/out.tmp $DRV/base.tmp
    [ $bad = 0 ]
}

# ------------------------------------------------------------------ instalacion
# install_failed: version that failed + revision of the installer that failed (a newer
# installer tries again: it may know how to install what the old one could not)
MYREV=$(sys_rev "$0")
fail()
{
    log "ERROR: $*"
    # la SD desaparecio a mitad (el reproductor arranco con un cable de PC y paso a
    # almacenamiento USB): no es culpa del payload; sin marca, se reintenta en el siguiente arranque
    if sd_ok; then { echo "$NEWV"; echo "rev $MYREV"; } > $HM/install_failed
    else log "la SD se desmonto durante la instalacion: se reintentara en el siguiente arranque"; fi
    rm -rf $DRV
    stock_close
    sync
    return 1
}

# destino en /usr/data/hibymod de una ruta del payload ("" = no se instala ahi)
dest_of()
{
    case "$1" in
        bin/hibymod_disp.so) echo preload/hibymod_disp.so ;;
        bin/*)               echo shell/${1#bin/} ;;
        shell/*|theme/*)     echo $1 ;;
        sys/*)               echo $1 ;;
        mirror/*)            echo payload_mirror/${1#mirror/} ;;
        *)                   echo "" ;;
    esac
}

# One installation at a time (rev 4). S95hibymod runs "late" at boot and shells since 0.9.2
# also ran it when the card mounted after they started: two copies wrote the same .new files and
# failed each other (VM 18-12, update 1.2.3 -> 1.2.4 from the card). The second one now leaves.
install_lock()
{
    mkdir -p $TMPD 2>/dev/null
    if ! mkdir $TMPD/install.lock 2>/dev/null; then
        # the owner writes its pid right after mkdir: an empty pid is a lock being taken now, not a
        # stale one (two copies started in the same second both installed: VM 19-12). Stale only
        # if still empty after a few seconds or its process is gone.
        op=; i=0
        while [ $i -lt 5 ]; do
            op=$(cat $TMPD/install.lock/pid 2>/dev/null); [ -n "$op" ] && break
            sleep 1; i=$((i + 1))
        done
        if [ -n "$op" ] && kill -0 "$op" 2>/dev/null; then
            log "otra instalacion en curso (pid $op): esta no hace nada"
            return 1
        fi
        rm -rf $TMPD/install.lock; mkdir $TMPD/install.lock 2>/dev/null || return 1
    fi
    echo $$ > $TMPD/install.lock/pid
}
do_install()
{
    install_lock || return 1
    do_install_locked; r=$?
    rm -rf $TMPD/install.lock
    return $r
}
do_install_locked()
{
    NEWV=$(sd_ver)
    OLDV=$(installed_ver)
    first=0; [ -n "$OLDV" ] || first=1
    log "instalando ByOS $NEWV (instalada: ${OLDV:-ninguna})"
    [ -f $PL/MANIFEST.md5 ] || { fail "falta MANIFEST.md5"; return 1; }
    (cd $PL && md5sum -c MANIFEST.md5 >/dev/null 2>&1) || { fail "payload danado o incompleto en la SD (vuelve a copiar la carpeta ByOS)"; return 1; }
    [ "$(pl_model)" = $MODEL ] || { fail "este payload es para otro reproductor ($(pl_model)), no para este ($MODEL): no se instala nada"; return 1; }
    mkdir -p $HM || { fail "no puedo crear $HM"; return 1; }

    # derived files (derive/): built and checked in $DRV before anything is changed
    stock_open || { fail "tema de fabrica no disponible"; return 1; }
    derive_prepare || { fail "this payload does not fit the firmware of this player (see the lines above); nothing was changed"; return 1; }
    # everything to install: the files of the payload + the derived ones
    # sys/ first (rev 4): if the copy stops half way, the newer installer is already in place and,
    # being a newer revision, tries again at the next start
    { awk 'NF >= 2 && $2 ~ /^sys\//' $PL/MANIFEST.md5; awk 'NF >= 2 && $2 !~ /^sys\//' $PL/MANIFEST.md5; cat $DRV/list; } > $DRV/all || { fail "no puedo escribir en $TMPD"; return 1; }

    # espacio: ficheros nuevos + el mayor (copia .new) + tema de fabrica si falta + 1 MB
    need=1024; big=0
    while read -r sum f; do
        d=$(dest_of $f); [ -n "$d" ] || continue
        sz=$(( ($(wc -c < "$(src_of $f)") + 1023) / 1024 ))
        [ $sz -gt $big ] && big=$sz
        [ -e $HM/$d ] || need=$((need + sz))
    done < $DRV/all
    SUBS=$(for s in $ALLSUBS; do if [ -d $PL/theme/$s ] || [ -d $DRV/files/theme/$s ]; then printf '%s ' $s; fi; done)
    for s in $SUBS; do
        [ -d $TH/$s ] || need=$((need + $(du -sk $STOCK/$s | cut -f1)))
    done
    need=$((need + big))
    avail=$(df -k $DATA 2>/dev/null | awk 'NR==2{print $4}')
    [ "${avail:-0}" -gt $need ] || { fail "sin espacio en $DATA: hay ${avail:-?} KB, hacen falta $need KB"; return 1; }

    # a partir de aqui una instalacion cortada se repite en el siguiente arranque
    rm -f $HM/payload_version $HM/install_failed
    sync

    # lista de destinos de esta version (payload_files)
    mkdir -p $TMPD; : > $TMPD/newfiles
    while read -r sum f; do
        d=$(dest_of $f)
        case "$d" in ''|payload_mirror/*) ;; *) echo "$d" >> $TMPD/newfiles ;; esac
    done < $DRV/all

    # 1. tema: copia completa de fabrica de cada sub del payload + nuestros ficheros
    for s in $SUBS; do
        theme_base $s || { fail "no se pudo copiar el tema de fabrica $s"; return 1; }
    done
    # ficheros nuestros de la version anterior que ya no estan: vuelve el de fabrica
    if [ -f $HM/payload_files ]; then
        while read -r d; do
            grep -qx "$d" $TMPD/newfiles 2>/dev/null && continue
            case "$d" in
                theme/*) r=${d#theme/}
                         if [ -f "$STOCK/$r" ]; then cp -p "$STOCK/$r" "$TH/$r"; else rm -f "$TH/$r"; fi ;;
                shell/*|preload/*|sys/*) rm -f "$HM/$d" ;;
            esac
        done < $HM/payload_files
    fi 2>/dev/null
    stock_close

    # 2. ficheros del payload (binarios con permiso de ejecucion)
    while read -r sum f; do
        d=$(dest_of $f); [ -n "$d" ] || continue
        mode=; case "$f" in bin/hibymod_disp.so|bin/cacert.pem|sys/*) mode=644 ;; bin/*) mode=755 ;; esac
        put "$(src_of $f)" "$HM/$d" $mode || { fail "no se pudo copiar $f"; return 1; }
    done < $DRV/all
    # obsoletos del payload_mirror
    (cd $HM/payload_mirror 2>/dev/null && find . -type f) | while read -r f; do
        [ -f "$PL/mirror/$f" ] || [ -f "$DRV/files/mirror/$f" ] || rm -f "$HM/payload_mirror/$f"
    done

    # 3. inicio de fabrica sin launcher (hiby_player.sh lo usa si el launcher no arranca):
    #    iconos y vista normales del tema, tambien cuando el espejo esta activo (solo con
    #    inicio espejo; tema del inicio: HOMETH)
    if [ -n "$MIRROR_PNG" ]; then
        rm -rf $HM/mirror_bak; mkdir -p $HM/mirror_bak
        for f in $PL/theme/litegui/$HOMETH/launcher/*.png; do
            [ -f "$f" ] && { put "$f" $HM/mirror_bak/$(basename "$f") || { fail "mirror_bak"; return 1; }; }
        done
        put "$(src_of theme/layout/$HOMETH/launcher/hiby_launcher_apps.view)" $HM/launcher_view.bak || { fail "launcher_view.bak"; return 1; }
    fi
    rm -f $HM/mirror_on
    mirror_apply || { fail "no se pudo aplicar el inicio espejo"; return 1; }

    # 4. capturas de apps del launcher: se regeneran (la interfaz puede haber cambiado)
    [ "$OLDV" != "$NEWV" ] && rm -rf $HM/shell/cache

    # 5. libreria de pantalla: preload_ok solo con la libreria ya en su sitio y verificada,
    #    en la primera instalacion y si no se ha desactivado (orden SIN_LAUNCHER)
    if [ $first = 1 ] && [ ! -f $DATA/.hibymod_nopreload ] && cmp -s $PL/bin/hibymod_disp.so $HM/preload/hibymod_disp.so; then
        touch $HM/preload_ok
    fi

    # 6. fondos a /Pictures de la SD (solo los que falten)
    mkdir -p $SDM/Pictures 2>/dev/null
    for f in $PL/Pictures/*; do
        [ -f "$f" ] || continue
        [ -e "$SDM/Pictures/$(basename "$f")" ] || cp "$f" "$SDM/Pictures/" 2>/dev/null
    done

    # 7. registro y version (lo ultimo)
    mv -f $TMPD/newfiles $HM/payload_files
    echo "$SUBS" > $HM/payload_subs
    rm -f $HM/install_nowait
    rm -rf $DRV
    echo "$NEWV" > $HM/payload_version
    sync
    log "ByOS $NEWV instalado ($(du -sk $HM/shell $HM/preload $TH 2>/dev/null | awk '{s+=$1} END{print s}') KB)"
    return 0
}

# Is what is installed exactly what the card's payload installs? Changes nothing (only logs).
# Before rev 4 two installers could run at once (the boot script and the shell, both "late") and
# leave a wrong file behind that no hash noticed afterwards: an update 1.2.3 -> 1.2.4 from the
# card installed the About layout as the status bar's topbar.view, the status bar disappeared and
# the shell never recognised HiBy's home again (VM 18-12). The 1.2.4 shell runs this once on the
# first start of a version and reinstalls when it fails.
#   payload files: md5 of the installed copy against MANIFEST.md5 (one md5sum run);
#   derived files: sha256 of the installed copy against the result derive/INDEX states.
# Theme files that the mirror home replaced (mirror_on) are compared with the mirror's copy.
# "opt" derived files the installer skipped (not in payload_files) are the firmware's own: not
# checked. Files the shell edits on purpose (SHELL_EDITED) are rebuilt here (derive_one) and
# compared without those edits. Exit 0 = everything matches, 1 = some file differs (the first
# ones are logged), 2 = cannot check now (no payload, other version on the card, an installation
# is running).
# volume.dlg: Settings > Sound > Volume Indicator (vol_ui_apply in hibyshell.c) adds or removes its
# "visible":"hide", lines
SHELL_EDITED=" theme/layout/theme3/dialog/volume.dlg "
nohide() { grep -v '^[[:space:]]*"visible":"hide",[[:space:]]*$' "$1"; }
do_verify()
{
    [ -f $PL/MANIFEST.md5 ] && [ -n "$(sd_ver)" ] || { log "verify: no hay payload en la SD"; return 2; }
    [ "$(sd_ver)" = "$(installed_ver)" ] || { log "verify: la SD tiene $(sd_ver) y esta instalada $(installed_ver): no se compara"; return 2; }
    [ "$(pl_model)" = $MODEL ] || { log "verify: el payload de la SD es para otro reproductor ($(pl_model)): no se compara"; return 2; }
    op=$(cat $TMPD/install.lock/pid 2>/dev/null)
    if [ -n "$op" ] && kill -0 "$op" 2>/dev/null; then log "verify: instalacion en curso (pid $op)"; return 2; fi
    mkdir -p $TMPD || return 2
    mir=0; [ -f $HM/mirror_on ] && mir=1
    # 1. payload files -> "md5  path under $HM" (dest_of in awk: one pass, no process per file)
    awk -v mir=$mir '
        NF >= 2 && $2 !~ /\.\./ {
            f = $2; d = ""
            if (f == "bin/hibymod_disp.so") d = "preload/hibymod_disp.so"
            else if (f ~ /^bin\//) d = "shell/" substr(f, 5)
            else if (f ~ /^(shell|theme|sys)\//) d = f
            else if (f ~ /^mirror\//) { d = "payload_mirror/" substr(f, 8); mm[substr(f, 8)] = $1 }
            if (d == "") next
            n++; dd[n] = d; s[n] = $1
        }
        END {
            for (i = 1; i <= n; i++) {
                x = s[i]
                if (mir && dd[i] ~ /^theme\// && (substr(dd[i], 7) in mm)) x = mm[substr(dd[i], 7)]
                print x "  " dd[i]
            }
        }' $PL/MANIFEST.md5 > $TMPD/verify.md5 || return 2
    nf=$(wc -l < $TMPD/verify.md5)
    (cd $HM && md5sum -c $TMPD/verify.md5 2>&1) | grep -v ': OK$' | grep -v '^md5sum:' | sed 's/: [^:]*$//' > $TMPD/verify.bad
    # 2. derived files
    if [ -f $PL/derive/INDEX ]; then
        : > $TMPD/verify.seen
        DRV=$TMPD/verify_derive; rm -rf $DRV; mkdir -p $DRV || return 2
        while read -r kind dest want base bsum strip id rest; do
            case "$kind" in req|opt) ;; *) continue ;; esac
            case "$dest $base $id" in *..*) continue ;; esac
            d=$(dest_of "$dest"); [ -n "$d" ] || continue
            grep -qxF "$dest" $TMPD/verify.seen && continue
            case "$d" in
                payload_mirror/*) [ -f "$HM/$d" ] || continue ;;    # not built for this firmware
                *) grep -qxF "$d" $HM/payload_files 2>/dev/null || continue ;;
            esac
            case "$SHELL_EDITED" in
                *" $dest "*)
                    # the expected file itself (first recipe whose firmware base matches), without
                    # the lines the shell may have changed
                    [ -n "$STOCK" ] || stock_open || { echo "$dest" >> $TMPD/verify.seen; continue; }
                    b=$(drv_base "$base")
                    [ -n "$b" ] && [ -f "$b" ] && [ "$(sha_of "$b")" = "$bsum" ] && derive_one "$b" "$strip" "$id" "$want" || continue
                    echo "$dest" >> $TMPD/verify.seen; nf=$((nf + 1))
                    nohide $DRV/out.tmp > $DRV/a.tmp; nohide "$HM/$d" > $DRV/b.tmp 2>/dev/null
                    cmp -s $DRV/a.tmp $DRV/b.tmp || echo "$d" >> $TMPD/verify.bad
                    continue ;;
            esac
            echo "$dest" >> $TMPD/verify.seen
            exp=$want
            if [ $mir = 1 ]; then
                case "$d" in theme/*) [ -f "$HM/payload_mirror/${d#theme/}" ] && exp=$(sha_of "$HM/payload_mirror/${d#theme/}") ;; esac
            fi
            nf=$((nf + 1))
            [ "$(sha_of "$HM/$d")" = "$exp" ] || echo "$d" >> $TMPD/verify.bad
        done < $PL/derive/INDEX
        [ -z "$STOCK" ] || stock_close
        rm -rf $DRV $TMPD/verify.seen
    fi
    nb=$(wc -l < $TMPD/verify.bad)
    if [ "$nb" -gt 0 ]; then
        log "verify: ByOS $(sd_ver): $nb de $nf ficheros no coinciden con la SD: $(head -n 5 $TMPD/verify.bad | tr '\n' ' ')"
        rm -f $TMPD/verify.md5 $TMPD/verify.bad
        return 1
    fi
    log "verify: ByOS $(sd_ver): los $nf ficheros coinciden con la SD"
    rm -f $TMPD/verify.md5 $TMPD/verify.bad
    return 0
}

# ha que instalar? (version de la SD distinta y no fallida ya con esa misma version)
pending()
{
    v=$(sd_ver)
    [ -n "$v" ] || return 1
    [ "$v" = "$(installed_ver)" ] && return 1
    fr=$(sed -n '2s/^rev //p' $HM/install_failed 2>/dev/null)
    if [ "$v" = "$(ver_of $HM/install_failed)" ] && [ "${fr:-1}" = "$MYREV" ]; then
        [ -f $TMPD/install_failed_logged ] || { log "ByOS $v ya fallo antes: no se reintenta (hibyos_install.sh install para forzar)"; touch $TMPD/install_failed_logged; }
        return 1
    fi
    return 0
}

# ------------------------------------------------------------------ HiBy's settings (user.ini)
# hiby_player keeps its settings struct as is in /usr/data/user.ini (0xad0 bytes,
# docs/research_settings_api.md) and rewrites it in place on every change (fopen "wb" + fwrite
# + fclose, no fsync: settings_save 0x42a2a0). /usr/data is mounted without -o sync, so a power
# cut in the seconds after a save can leave it empty; at its next start the player finds no
# 0xff header (settings_load 0x42ae40), loads its defaults and saves them: light theme, first-run
# wizard, region and time zone gone. The shell keeps a last-known-good copy (state/user.ini.good,
# src/health.inc.c); here, before the player starts, it is put back when user.ini is
#   damaged            missing, shorter than 0xad0 bytes, or without the 0xff header: what makes
#                      the player load its defaults;
#   reset to defaults  0xad0 bytes with the header, but version word 0 (the player's fallback
#                      writes its defaults with version 0 and stamps the version only at its next
#                      save, 0x42b110) or no region (0x814: set by the first-run wizard, empty
#                      only in the defaults).
# The copy is used only if it is complete, of this firmware's format (0xad0 bytes, header 0xff,
# version 0x0134fe6e: hiby_player v1.3; with any other format all this does nothing) and
# configured (region set). HiBy's own "Restore factory settings" deletes every entry of /data
# that is not a dot file (recovery_all.sh), state/ included: a deliberate reset is never undone.
# Region and time zone (their own files) are put back the same way when missing.
UI_SIZE=2768
UI_VER="6e fe 34 01"
ui_state()   # FILE -> ok | missing | short | header | defaults | other
{
    [ -f "$1" ] || { echo missing; return; }
    s=$(wc -c < "$1" 2>/dev/null | tr -d ' ')
    [ "${s:-0}" -ge $UI_SIZE ] 2>/dev/null || { echo short; return; }
    h=$(od -An -tx1 -N 8 "$1" 2>/dev/null | tr '\n' ' ' | tr -s ' ')
    case "$h" in " ff 00 00 00 "*) ;; *) echo header; return ;; esac
    v=${h# ff 00 00 00 }; v=${v% }
    r=$(od -An -tx1 -j 2068 -N 4 "$1" 2>/dev/null | tr -d ' \n')
    if [ "$v" = "00 00 00 00" ] || [ "$r" = 00000000 ]; then echo defaults; return; fi
    if [ "$v" = "$UI_VER" ] && [ "$s" = $UI_SIZE ]; then echo ok; return; fi
    echo other
}
userini_guard()
{
    [ $UI_GUARD = 1 ] || return 0                # R3 II's v1.3 format only (UI_GUARD above)
    U=${HIBYOS_USERINI:-$DATA/user.ini}
    G=$HM/state/user.ini.good
    mkdir -p $TMPD 2>/dev/null; : > $TMPD/userini_checked     # the shell may keep a new copy this start
    s=$(ui_state $U)
    case $s in
      missing|short|header|defaults)
        if [ "$(ui_state $G)" != ok ]; then
            [ $s = defaults ] || [ $s = missing ] || log "ajustes de HiBy: user.ini $s y sin copia buena"
        elif cp $G $U.byos && [ "$(ui_state $U.byos)" = ok ] && sync && mv -f $U.byos $U; then
            sync; echo $s > $TMPD/userini_restored
            log "ajustes de HiBy: user.ini $s -> copia buena restaurada"
        else
            rm -f $U.byos; log "ajustes de HiBy: user.ini $s, no se pudo restaurar la copia"
        fi ;;
    esac
    D=$(dirname $U)
    if [ ! -s $D/region ] && [ -s $HM/state/region.good ]; then
        cp $HM/state/region.good $D/region.byos && sync && mv -f $D/region.byos $D/region && sync && log "ajustes de HiBy: region restaurada"
    fi
    z=$(cat $HM/state/localtime.good 2>/dev/null)
    if [ ! -e $D/localtime ] && [ -n "$z" ] && [ -f "$z" ]; then
        ln -sfn "$z" $D/localtime && sync && log "ajustes de HiBy: zona horaria restaurada ($z)"
    fi
    return 0
}

# ByOS is drawn for the player's dark theme (theme3; R1 theme2). After a factory reset the player starts
# with the light one and its menus show over ByOS. user.ini is the player's settings struct as
# is (docs/research_settings_api.md); the UI theme is the 32-bit value at 0x1c (2 = dark,
# found by comparing the file before and after changing it in the stock settings). On the R1 the
# dark theme is theme2 and its value is 1 (DARK, set per player above; same offsets).
# A light theme the user picked in HiBy's own settings while ByOS ran (state/theme_light, kept by
# the shell, src/health.inc.c) is respected: the player then runs in "stock mode" (stock_binds).
# R3 II only (STOCK_MODE): on the R1 the dark theme is forced at every start, as before (see
# STOCK_MODE above).
dark_theme() {
    U=${HIBYOS_USERINI:-$DATA/user.ini}
    [ -f $U ] || return 0
    [ "$(wc -c < $U)" -ge 32 ] || return 0
    v=$(dd if=$U bs=1 skip=28 count=1 2>/dev/null | od -An -tu1 | tr -d ' ')
    if [ $STOCK_MODE = 1 ] && [ -f $HM/state/theme_light ]; then
        [ "$v" = 1 ] || rm -f $HM/state/theme_light   # back to dark in HiBy: no choice to keep
    elif [ "$v" != $DARK ]; then
        printf "\\00$DARK" | dd of=$U bs=1 seek=28 count=1 conv=notrunc 2>/dev/null && sync
        log "tema de la interfaz: $v -> $DARK (oscuro)"
    fi
    # "Theme color" tints every screen with a hue, ByOS included: always off. 32-bit flag at
    # 0x3e0 (0 off, 1 on; the hue itself is at 0x3dc and is left alone). Same method.
    [ "$(wc -c < $U)" -ge 996 ] || return 0
    c=$(dd if=$U bs=1 skip=992 count=1 2>/dev/null | od -An -tu1 | tr -d ' ')
    if [ "$c" != 0 ]; then
        printf '\000' | dd of=$U bs=1 seek=992 count=1 conv=notrunc 2>/dev/null && sync
        log "color del tema: $c -> 0 (desactivado)"
    fi
}

# Right before hiby_player: its first open of /dev/sa_hgl_dma allocates the 6 MiB HGL DMA buffer as ONE
# order-11 block ("rmem: no remem set, use kmalloc"). After an install has filled the page cache with
# the copied files it can fail ("sahd_open: malloc hgl memory error", "hgl_fb: Access hgl dma failed")
# and the player never draws: the HiBy logo stays for good (fresh R1 VM boots; the R3 II uses the
# same module, kernel and SPL). Clean pages back and compact them first.
mem_settle()
{
    sync
    echo 3 > /proc/sys/vm/drop_caches 2>/dev/null
    [ -w /proc/sys/vm/compact_memory ] && echo 1 > /proc/sys/vm/compact_memory 2>/dev/null
    log "memoria liberada antes del reproductor ($(awk '/MemFree/ {print $2}' /proc/meminfo) KB libres, $(big_free) bloques de 8 MiB)"
}
# Restart, not power off: a plain "reboot" switches these players off. hibyguard restarts through
# the watchdog it holds when asked (guard_reboot); without the guard, the watchdog is armed here and
# not fed (it resets in about 30 s). "reboot" only as the last resort.
restart_player()
{
    # the PC simulation (tools/simtest_install.sh sets HIBYOS_HM) must never restart the PC
    if [ -n "$HIBYOS_HM" ]; then log "simulacion: reinicio omitido"; return 0; fi
    sync
    if pidof hibyguard >/dev/null 2>&1; then
        mkdir -p $TMPD 2>/dev/null; : > $TMPD/guard_reboot; sleep 45   # the guard takes this start back (wd_reboot)
    fi
    boot_uncount
    # an unexpected close (no 'V') leaves the watchdog running unfed
    if echo 1 > /dev/watchdog 2>/dev/null; then sleep 45; fi
    reboot; sleep 30
}
# A restart that ByOS asks for is not a failed start: the safe-mode counter that the firmware's
# hiby_player.sh raised for this start goes back (once; boot_ok as in src/health.inc.c).
boot_uncount()
{
    [ -f $TMPD/boot_ok ] && return 0
    n=$(cat $FLAGS/.hibymod_bootfail 2>/dev/null); case "$n" in ''|*[!0-9]*) n=0 ;; esac
    mkdir -p $TMPD 2>/dev/null; echo $n > $TMPD/boot_ok
    [ $n -gt 0 ] || return 0
    echo $((n - 1)) > $FLAGS/.hibymod_bootfail.new && mv -f $FLAGS/.hibymod_bootfail.new $FLAGS/.hibymod_bootfail && sync
    log "reinicio del instalador: este arranque no cuenta (fallos $n -> $((n - 1)))"
}

# ------------------------------------------------------------------ HiBy's light theme ("stock mode")
# ByOS is made for the player's dark theme (theme3). In its light theme (user.ini 0x1c = 1,
# resources theme2), which it gets after a reset to defaults or by the user's choice (dark_theme),
# the player
#   - paints its status bar light blue (layout/theme2/topbar/topbar.view, "color":"0xe4f5fe")
#     under ByOS's white status glyphs (theme/topbar.py makes them for both themes): clock,
#     volume and battery were invisible, and every ByOS screen that takes HiBy's bar (home, apps,
#     Music, Now Playing) got a light strip instead of the black bar it recolours;
#   - shows its own light home instead of the mirror of the ByOS launcher (theme3 only): the
#     shell never recognised the home (is_home) and the ByOS launcher did not come up;
#   - draws its dialogs light, so the shell did not recognise them (ByOS sheets).
# Before the player starts, those theme2 paths get bind mounts: the status bar layout with a black
# background (rebuilt here from the firmware's own file: no HiBy text in the payload), and the
# home and dialog layouts of ByOS's theme3. HiBy's own pages keep its light theme; what ByOS reads
# from the player's frames is the same in both themes. Home and dialogs only while the ByOS
# launcher will run (the same test as hiby_player.sh: without it the mirror home would be empty).
stock_binds()
{
    [ $STOCK_MODE = 1 ] || return 0              # R3 II only (STOCK_MODE above)
    [ -n "$(installed_ver)" ] || return 0          # ByOS not installed (yet): nothing of ours in /usr/data
    tv=$RES/layout/theme2/topbar/topbar.view
    # in RAM (/tmp), made again at every start: nothing written to flash
    if [ -f $tv ] && ! mounted $tv && [ "$(grep -c '"color":"0xe4f5fe"' $tv)" = 1 ]; then
        mkdir -p $TMPD/stock && sed 's/"color":"0xe4f5fe"/"color":"0x000000"/' $tv > $TMPD/stock/topbar2.view &&
            grep -q '"color":"0x000000"' $TMPD/stock/topbar2.view &&
            mount -o bind $TMPD/stock/topbar2.view $tv || log "modo claro: no se pudo preparar la barra de estado"
    fi
    [ -f $HM/mirror_on ] || return 0
    if [ -f $HM/preload_ok ] || [ -f $HM/preload_once ]; then :; else return 0; fi
    [ ! -f $FLAGS/.hibymod_nopreload ] && [ -f $HM/preload/hibymod_disp.so ] && [ -x $HM/shell/hibyshell ] &&
        [ ! -f $HM/no_shell ] && [ ! -f $HM/no_launcher ] || return 0
    for s in layout/theme3/launcher litegui/theme3/launcher layout/theme3/dialog; do
        d=$RES/$(echo $s | sed 's#/theme3/#/theme2/#')
        [ -d $TH/$s ] && [ -d $d ] && ! mounted $d || continue
        mount -o bind $TH/$s $d || log "modo claro: no se pudo montar $s"
    done
}
# free blocks of order >= 11 (the HGL buffer's size) in /proc/buddyinfo ("Node 0, zone Normal" then
# one count per order from 0): a kernel without compaction (HiBy R1 V2.0: no compact_memory) cannot
# rebuild one once the page cache has broken them up
big_free()
{
    awk '{ for (i = 16; i <= NF; i++) n += $i } END { print n + 0 }' /proc/buddyinfo 2>/dev/null
}

case "$1" in
  settle)
    mem_settle
    exit 0
    ;;
  boot)
    # ByOS kernel started from RAM (os/kernel44/ramboot): on HiBy's kernel this jumps into the ByOS
    # kernel and does not return; on the ByOS kernel it turns zram on. Without kernel/byoskernel.sh
    # (the image is never part of a payload) nothing happens. First, so no install is cut by the jump.
    [ -f $HM/kernel/byoskernel.sh ] && /bin/sh $HM/kernel/byoskernel.sh boot </dev/null >/dev/null 2>&1
    clean_partial
    userini_guard
    dark_theme
    [ -n "$MIRROR_PNG" ] && [ -f $TH/$MIRROR_PNG ] && [ ! -f $HM/mirror_on ] && mirror_apply
    stock_binds
    if ! sd_ok; then
        # instalado (o sin payload la ultima vez): no se espera a la SD; si hay una version
        # nueva, la instala S95hibymod en cuanto se monte la SD (y reinicia)
        [ -n "$(installed_ver)" ] || [ -f $HM/install_nowait ] && exit 0
        i=0
        while [ $i -lt $((WAIT * 2)) ] && ! sd_ok; do sleep 0.5; i=$((i + 1)); done
        if ! sd_ok; then
            mkdir -p $HM && touch $HM/install_nowait
            log "sin SD tras ${WAIT} s: ByOS no instalado (se instalara al montarse la SD)"
            exit 0
        fi
    fi
    sd_migrate
    if pending; then
        do_install
        mem_settle
        # no 8 MiB block left and no way to make one: the player would never draw (HiBy logo for
        # good). The install is complete; the next boot starts with clean memory and installs nothing.
        if [ "$(big_free)" = 0 ] && [ ! -w /proc/sys/vm/compact_memory ] && [ -n "$(installed_ver)" ]; then
            log "sin bloque de 8 MiB para la pantalla tras instalar: reinicio"
            restart_player
        fi
    elif [ -z "$(installed_ver)" ] && [ ! -f $PL/VERSION ]; then
        mkdir -p $HM && [ ! -f $HM/install_nowait ] && touch $HM/install_nowait && log "no hay ByOS/payload en la SD"
    fi
    exit 0
    ;;
  late)
    sd_ok || exit 1
    sd_migrate
    pending || exit 1
    do_install || exit 1
    exit 0
    ;;
  install)
    sd_ok || { echo "SD no montada"; exit 1; }
    sd_migrate
    [ -f $PL/VERSION ] || { echo "no hay $PL/VERSION"; exit 1; }
    rm -f $HM/install_failed
    do_install || exit 1
    echo "reinicia para usar ByOS $(installed_ver)"
    ;;
  sysok)
    sys_ok "$2"
    exit $?
    ;;
  verify)
    sd_ok || { log "verify: SD no montada"; exit 2; }
    do_verify
    exit $?
    ;;
  status)
    echo "instalada: $(installed_ver || true)"
    sd_ok && echo "en la SD: $(sd_ver)" || echo "SD no montada"
    [ -f $HM/install_failed ] && echo "fallo con: $(cat $HM/install_failed)"
    [ -f $HM/mirror_on ] && echo "inicio espejo: si" || echo "inicio espejo: no"
    tail -n 5 $LOG 2>/dev/null
    ;;
  *)
    sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'
    exit 1
    ;;
esac
exit 0
