#!/bin/sh
# HIBYOS_SYS_REV=9
# ByOS: instala/actualiza en /usr/data/hibymod el payload de la SD (ByOS/payload).
# El rootfs no tiene sitio: shell, binarios, libreria de pantalla y tema viven en la
# particion de datos (UBIFS, sobrevive al flasheo). Ver docs/INSTALLER.md.
#
#   hibyos_install.sh boot      antes del reproductor (hiby_player.sh). Sin nada que hacer
#                               no espera a la SD; solo si ByOS aun no esta instalado la monta
#                               (la espera como mucho $WAIT s), instala y la suelta.
#   hibyos_install.sh late      desde S95hibymod con la SD ya montada. Sale con 0 si ha
#                               instalado o si lo hara el proximo arranque (el que llama
#                               reinicia; desde S95hibymod lo hace el instalador), 1 si no habia
#                               nada que hacer o no se pudo, 3 si la SD se fue a mitad, 4 si no
#                               hay sitio en la memoria interna, 5 si otra instalacion esta en curso.
#   hibyos_install.sh install   a mano (ADB): instala aunque la version sea la misma. Mismos codigos.
#   hibyos_install.sh status    versiones instalada y de la SD
#   hibyos_install.sh verify    compara lo instalado con el payload de la SD (no cambia nada):
#                               0 todo coincide, 1 hay ficheros distintos, 2 no se puede comprobar
#   hibyos_install.sh sysok NOMBRE  0 si /usr/data/hibymod/sys/NOMBRE es un sustituto valido
#                               de ese script del rootfs (ver "sustitutos" abajo, docs/OTA.md)
#
# Garantias: verifica el MANIFEST.md5 antes de tocar nada; lo que cambia se copia entero a .new
# al lado de lo instalado y se comprueba, y solo entonces se pone todo en su sitio, ya sin la SD
# (rev 9, "the card can go away" abajo); payload_version se escribe lo ultimo (una instalacion
# cortada se termina o se repite); el estado del usuario (launcher.conf,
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
# kernel/byoskernel.sh is installed, os/kernel44/ramboot; rev 8 draws the home picture as part of the
# installation, mirror_draw, mounts the card itself for a first installation, sd_early, shows how far it is,
# splash_on, and restarts the player after an update from the card instead of switching it off; rev 9: a card that
# goes away at any moment leaves the installed version as it was): the HiBy R3 II
# (2025) and the HiBy R1. The player is read from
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

# HiBy mounts the card when its player starts, that is after "boot". So a first installation used to wait
# here for nothing, was done later by S95hibymod with the player already up, and ended in a "reboot", which
# switches the R3 II off. Now "boot" mounts the card itself while ByOS is not installed (with the firmware's
# own command, sys_server "mount -t vfat,exfat"), installs, and unmounts it before the player starts.
# The install lock is held all that time, so that "late" (S95hibymod sees the card too) does nothing.
SDDEV=${HIBYOS_SDDEV:-/dev/mmcblk0}
SD_EARLY=0
sd_early()
{
    [ -b $SDDEV ] || return 1
    [ $SD_EARLY = 0 ] || return 1                       # tried already: not a card that can be mounted
    SD_EARLY=1; sleep 0.5                               # the partition appears just after the disk
    d=$SDDEV; [ -b ${SDDEV}p1 ] && d=${SDDEV}p1
    mkdir -p $SDM 2>/dev/null
    mount -t vfat,exfat $d $SDM 2>/dev/null && sd_ok || return 1
    SD_EARLY=2
}
sd_release()
{
    [ $SD_EARLY = 2 ] || return 0
    cd /; sync; i=0
    while [ $i -lt 20 ]; do umount $SDM 2>/dev/null && break; sleep 0.5; i=$((i + 1)); done
    [ $i -lt 20 ] || umount -l $SDM 2>/dev/null
    SD_EARLY=0
}

# ADB over USB (Settings > Developer): S95hibymod turns it on 8 s after it sees the card. While an installation
# holds the player back there is no USB gadget yet, and hibymod_adb.sh then changes the choice to Wi-Fi for good
# (the owner's R3 II, 25-12). So it is noted before (adb_note) and put back: in this start, once the player has made
# the gadget (adb_watch), or at the next one if the player is restarted first (adb_back).
ADBF=$FLAGS/.hibymod_adbmode
ADBK=$FLAGS/.hibymod_adbkeep
adb_note() { if [ "$(cat $ADBF 2>/dev/null)" = usb ] && [ -f $FLAGS/.hibymod_adbusb_ok ]; then : > $ADBK; fi; }
adb_back()
{
    [ -f $ADBK ] || return 0
    rm -f $ADBK
    [ "$(cat $ADBF 2>/dev/null)" = usb ] || { echo usb > $ADBF; sync; }
}
adb_watch()
{
    [ -f $ADBK ] || return 0
    (
        i=0
        while [ $i -lt 60 ]; do
            sleep ${HIBYOS_ADB_STEP:-3}; i=$((i + 1))
            [ "$(cat $ADBF 2>/dev/null)" = usb ] && continue                                        # not changed (yet)
            [ -n "$(cat ${HIBYOS_UDC:-/sys/kernel/config/usb_gadget/android0/UDC} 2>/dev/null)" ] || continue
            sleep ${HIBYOS_ADB_STEP:-3}; ${HIBYOS_ADB:-/usr/bin/hibymod_adb.sh} usb; break
        done
        rm -f $ADBK
    ) </dev/null >/dev/null 2>&1 &
}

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
# este mismo script: si hay uno mas nuevo y valido instalado, se usa ese (el de la SD, llamado a mano, se compara con el)
case "$1" in
  boot|late|install)
    if [ -z "$HIBYOS_SELF" ] && sys_ok hibyos_install.sh &&
        { [ "$0" = $ROOTBIN/hibyos_install.sh ] || [ "$(sys_rev $SYSD/hibyos_install.sh)" -gt "$(sys_rev "$0")" ]; }; then
        export HIBYOS_SELF=sys
        exec /bin/sh $SYSD/hibyos_install.sh "$@"
    fi ;;
esac
# From memory: sh reads a script while it runs it, and one on the card would keep the card open after it is lent to a
# computer. FROM: file to run, checked by the caller.
run_from_ram()
{
    from=$1; shift
    mkdir -p $TMPD && cp "$from" $TMPD/installer.$$ && cmp -s "$from" $TMPD/installer.$$ && sh -n $TMPD/installer.$$ 2>/dev/null ||
        { rm -f $TMPD/installer.$$; return 0; }
    export HIBYOS_RAM=1
    exec /bin/sh $TMPD/installer.$$ "$@"
}
case "$0" in "$SDM"/*) [ -n "$HIBYOS_RAM" ] || run_from_ram "$0" "$@" ;; esac
MYREV=$(sys_rev "$0")
[ -z "$HIBYOS_RAM" ] || rm -f "$0"

log()
{
    m="$(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null) $*"
    [ -t 1 ] && echo "$*"
    mkdir -p $TMPD 2>/dev/null; echo "$m" >> $TMPD/install.txt 2>/dev/null
    sd_ok && [ -d $SDM/ByOS ] && echo "$m" >> $LOG 2>/dev/null   # sin SD: el punto de montaje vacio es la memoria interna
    return 0                                                     # (it is the last thing some steps do: never their result)
}

ver_of() { [ -f "$1" ] && head -n 1 "$1" 2>/dev/null | tr -d '\r\n\t '; }
installed_ver() { ver_of $HM/payload_version; }
sd_ver() { ver_of $PL/VERSION; }
# the player a payload is for (MODEL file; none = r3ii_2025)
pl_model() { m=$(ver_of $PL/MODEL); echo ${m:-r3ii_2025}; }

nfiles() { find "$1" -type f 2>/dev/null | wc -l; }
mounted() { grep -q " $1 " $MOUNTS 2>/dev/null; }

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

# Files of the factory's SUB that our copy in $TH has not got, or has not got whole (a power cut can leave empty what had
# just been copied), except those of LIST (paths under $HM), which are ByOS's own. Fails if it cannot tell. (This list and
# all the others made in $TMPD are counted before they are used: when the memory is full they are written short, or empty,
# and the tools of the player do not say so.)
sums() { (cd "$1" && find . -type f ! -name .hibyos_complete | xargs -r md5sum); }
lacks()         # SUB FACTORY_FOLDER LIST
{
    mkdir -p $TMPD; own=$3; [ -f "$own" ] || own=/dev/null
    sums $2 > $TMPD/sums.f && sums $TH/$1 > $TMPD/sums.h || return 1
    [ -s $TMPD/sums.f ] && [ "$(wc -l < $TMPD/sums.f)" = "$(nfiles $2)" ] || return 1
    awk -v s="theme/$1/" '
        k == 1 { if (index($0, s) == 1) own[substr($0, length(s) + 1)] = 1; next }
        k == 2 { have[$0] = 1; next }
        !($0 in have) && !(substr($0, 37) in own) { print substr($0, 37) }' k=1 $own k=2 $TMPD/sums.h k=3 $TMPD/sums.f
}
# $TH/<sub> = a whole copy of the factory's (.hibyos_complete: whole, and written to the flash)
theme_base()
{
    d=$TH/$1
    [ -f $d/.hibyos_complete ] && return 0
    if [ ! -d $d ]; then
        mkdir -p $d && cp -a $STOCK/$1/. $d/ || return 1
    else
        lacks $1 $STOCK/$1 $DRV/own > $TMPD/lacks || return 1
        while read -r f; do mkdir -p "$(dirname "$d/$f")" && cp -p "$STOCK/$1/$f" "$d/$f" || return 1; done < $TMPD/lacks
        l=$(lacks $1 $STOCK/$1 $DRV/own) && [ -z "$l" ] || return 1
    fi
    [ "$(nfiles $d)" -ge "$(nfiles $STOCK/$1)" ] || return 1
    sync; touch $d/.hibyos_complete
}

# Un $TH/<sub> incompleto que no es del payload (p. ej. theme2 con solo nuestros ficheros, o la copia de una primera
# instalacion que se corto) taparia entero el de fabrica al montarlo: se quita. Barato si ya esta comprobado.
clean_partial()
{
    for s in $ALLSUBS; do
        d=$TH/$s
        [ -d $d ] && [ ! -f $d/.hibyos_complete ] || continue
        mounted $RES/$s && continue
        [ -d $RES/$s ] || continue
        case " $(cat $HM/payload_subs 2>/dev/null) " in
            *" $s "*) continue ;;          # del payload: lo completa la instalacion
        esac
        if l=$(lacks $s $RES/$s $HM/payload_files) && [ -z "$l" ]; then
            sync; touch $d/.hibyos_complete
        else
            rm -rf $d && log "tema: $s incompleto, quitado (se usa el de fabrica)"
        fi
    done
}

# ------------------------------------------------------------------ inicio espejo
# El inicio de fabrica pasa a ser un espejo del launcher cuando hibyshell ha generado
# launcher/mirror.png (en el primer arranque aun no existe: se queda el inicio normal).
# MIRROR_PNG (arriba, por reproductor): vacio = sin inicio espejo.
# HiBy's player reads mirror.png only when it starts, so the shell just installed draws it here, before
# that. Without it the home behind HiBy's own transitions kept the icons of the version before until the
# next restart, and a clean install needed one restart more (first_setup_tick in src/hibyshell.c: still
# what happens if this fails). DRAW_WHEN=next: the player is already running ("late", "install"), so the
# picture and its signature count from the next start. Not run for a payload whose shell does not have
# the option (the installer that comes with it, which may still be waiting to be put in place, does not name it).
DRAW_WHEN=
mirror_draw()
{
    c=$HM/shell/hibyshell; own=$SYSD/hibyos_install.sh; [ ! -f $own.new ] || own=$own.new
    [ -z "$HIBYOS_HM" ] || c=$HIBYOS_DRAW                    # PC simulation: only with a stand-in
    [ -n "$MIRROR_PNG" ] && [ -n "$c" ] && [ -x "$c" ] && grep -q -e --draw-home $own 2>/dev/null || return 0
    "$c" --draw-home $DRAW_WHEN </dev/null >/dev/null 2>&1 &
    p=$!; i=0
    while [ $i -lt ${HIBYOS_DRAW_MAX:-40} ] && kill -0 $p 2>/dev/null; do sleep 0.5; i=$((i + 1)); done
    if kill -9 $p 2>/dev/null; then log "imagen del inicio: sin terminar a tiempo (la hara el shell)"; wait $p 2>/dev/null; return 0; fi
    if wait $p; then log "imagen del inicio dibujada"; else log "imagen del inicio: no se pudo dibujar (la hara el shell)"; fi
    return 0
}
mirror_ready() { [ -n "$MIRROR_PNG" ] && [ -s $TH/$MIRROR_PNG ] && [ -d $HM/payload_mirror ]; }
mirror_apply()  # what differs is copied as NAME.put and written to the flash, and only then takes the place of the one there
{
    mirror_ready || return 0
    mkdir -p $TMPD; (cd $HM/payload_mirror && find . -type f) > $TMPD/mirror.l
    [ "$(wc -l < $TMPD/mirror.l)" = "$(nfiles $HM/payload_mirror)" ] || return 1
    mn=0
    while read -r f; do
        cmp -s "$HM/payload_mirror/$f" "$TH/$f" && continue
        mkdir -p "$(dirname "$TH/$f")" && cp "$HM/payload_mirror/$f" "$TH/$f.put" && cmp -s "$HM/payload_mirror/$f" "$TH/$f.put" ||
            { rm -f "$TH/$f.put"; return 1; }
        echo "$f"; mn=$((mn + 1))
    done < $TMPD/mirror.l > $TMPD/mirror.n
    [ "$(wc -l < $TMPD/mirror.n)" = $mn ] || { find $TH -name '*.put' | xargs -r rm -f; return 1; }
    [ $mn = 0 ] || sync
    while read -r f; do mv -f "$TH/$f.put" "$TH/$f" || return 1; done < $TMPD/mirror.n
    rm -f $TMPD/mirror.l $TMPD/mirror.n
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
# firmware's own file stays in use. The recipes are read from $RCP: the copy in memory when
# installing (the card can go away), the card's when only comparing ("verify").
RCP=$PL/derive
sha_of() { sha256sum < "$1" 2>/dev/null | cut -d' ' -f1; }
in_man() { grep -q "^[0-9a-f]*  $1\$" $MAN; }                    # is it one of the files of the payload itself?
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
    ops=$RCP/$3.ops; add=$RCP/$3.add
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

# builds every derived file in $DRV/files/<payload path>
derive_prepare()
{
    true > $DRV/seen
    [ -f $RCP/INDEX ] || return 0
    while read -r kind dest want base bsum strip id rest; do
        case "$kind" in req|opt) ;; *) continue ;; esac
        [ -n "$id" ] && [ -n "$(dest_of "$dest")" ] || continue
        case "$dest $base $id" in *..*) continue ;; esac
        [ -f "$DRV/files/$dest" ] || in_man "$dest" && continue
        b=$(drv_base "$base")
        [ -n "$b" ] && [ -f "$b" ] && [ "$(sha_of "$b")" = "$bsum" ] || continue
        derive_one "$b" "$strip" "$id" "$want" && mkdir -p "$(dirname "$DRV/files/$dest")" && mv -f $DRV/out.tmp "$DRV/files/$dest" ||
            log "derive: $dest: recipe $id did not give the expected file"
    done < $RCP/INDEX
    # what no line could build: the copy already installed if it is the right one; if not,
    # "req" stops the installation and "opt" is left out
    bad=0
    while read -r kind dest want rest; do
        case "$kind" in req|opt) ;; *) continue ;; esac
        d=$(dest_of "$dest"); [ -n "$d" ] || continue
        case "$dest" in *..*) continue ;; esac
        [ -f "$DRV/files/$dest" ] || in_man "$dest" && continue
        grep -qxF "$dest" $DRV/seen && continue
        echo "$dest" >> $DRV/seen
        if [ -f "$HM/$d" ] && [ "$(sha_of "$HM/$d")" = "$want" ] && mkdir -p "$(dirname "$DRV/files/$dest")" && cp "$HM/$d" "$DRV/files/$dest"; then
            log "derive: $dest: firmware file not recognised, the copy already installed is kept"
        elif [ "$kind" = req ]; then
            log "ERROR: derive: $dest cannot be built: the file of this firmware is not a known version"
            bad=1
        else
            log "derive: $dest skipped: the file of this firmware is not a known version (the firmware's own file stays in use)"
        fi
    done < $RCP/INDEX
    rm -f $DRV/out.tmp $DRV/base.tmp
    [ $bad = 0 ]
}

# ------------------------------------------------------------------ the card can go away
# HiBy's player lends the card to a computer some seconds after it starts with the cable in, choosing ADB over USB
# makes it do that once more, and anybody can pull the card out at any time. On the owner's R3 II (26-12) it was lent
# while the installer was checking it: the check passed (a card unmounted "lazily" stays readable for whoever has it
# open), every list read afterwards came out empty, and all the files of the installed version were deleted as "no
# longer in this version". Since rev 9:
#   - the list of files and the recipes of derive/ are copied to memory and checked there; nothing is decided from what
#     the card shows afterwards;
#   - every file that changes is first written whole next to the installed one ("NAME.new") and checked against that
#     list. Until all of them are there the installed version is not touched. Then they are put in place in one go,
#     which does not need the card any more;
#   - $STG says how far it got: a power cut before "ready" leaves the version there was; after it, the next start
#     finishes the job without the card (stage_resume), and so it does when putting the files in place failed. The
#     installer in sys/ is changed the very last: until then the one in charge of a start is one that knows $STG;
#   - with too little room for the new and the old files at once they are replaced one by one, as before rev 9, but only
#     files that are right, and nothing is deleted until all of them are in place;
#   - a card that went away is not a failure of the payload: exit code 3, tried again when the card is back;
#   - with the cable in at start-up, or without room while the player runs, the installation is left for the next start,
#     before the player (at_boot).
STG=$HM/stage
stage_clean()   # what an installation that did not finish left next to the installed files
{
    [ -d $STG ] || return 0
    [ ! -s $STG/want ] || (cd $HM && cut -c35- $STG/want | sed 's/$/.new/' | xargs rm -f)
    find $TH -name '*.put' 2>/dev/null | xargs -r rm -f
    rm -rf $STG
}
# Is every file of the version in $STG here, and right: as NAME.new, or in its place already? It is asked before
# anything is moved: an installer of before rev 9, which does not know $STG, may have put another version since.
# 0 yes, 1 no, 2 it cannot tell.
stage_whole()
{
    [ -s $STG/want ] || return 1
    wn=0
    while read -r h d; do
        if [ -f "$HM/$d.new" ]; then echo "$h  $d.new"; wn=$((wn + 1)); continue; fi
        case "$SHELL_EDITED" in *" $d "*) continue ;; esac
        # the mirror home may already have put its own copy there (it has a line of its own)
        case "$d" in theme/*) m=$HM/payload_mirror/${d#theme/}; [ ! -f "$m" ] || ! cmp -s "$m" "$HM/$d" || continue ;; esac
        echo "$h  $d"; wn=$((wn + 1))
    done < $STG/want > $TMPD/whole
    if [ "$(wc -l < $TMPD/whole)" != $wn ]; then rm -f $TMPD/whole; return 2; fi
    (cd $HM && LC_ALL=C md5sum -c $TMPD/whole >/dev/null 2>&1); wr=$?
    [ $wr = 0 ] || wr=1
    rm -f $TMPD/whole
    return $wr
}

# install_failed: the version that failed, the revision of the installer that failed (a newer installer tries again: it
# may know how to install what the old one could not), how many times, and what the payload looked like (one that was
# copied again is a new chance). Three times at most; but if what was missing is room, as soon as there is room (KB).
pl_look() { ls -lR $PL 2>/dev/null | md5sum | cut -d' ' -f1; }
failed_info()   # sets FV FR FN FL FS
{
    FV=; FR=; FN=; FL=; FS=
    [ -f $HM/install_failed ] || return 0
    { read -r FV; read -r x FR; read -r x FN; read -r x FL; read -r x FS; } < $HM/install_failed
    case "$FN" in ''|*[!0-9]*) FN=3 ;; esac
    case "$FS" in *[!0-9]*) FS= ;; esac
}
RUN=            # the player is running: its quick copy (fast/) is in use, and the programs that are replaced keep their room
LOST=           # the card went away
NOROOM=         # the KB that are needed, if they are not there
FIN=            # an installation that had stopped at the end was finished
LEFT=           # left for the next start
fail_note()
{
    failed_info; look=$(pl_look); n=1
    [ "$FV" = "$NEWV" ] && [ "$FR" = "$MYREV" ] && [ "$FL" = "$look" ] && n=$((FN + 1))
    { echo "$NEWV"; echo "rev $MYREV"; echo "tries $n"; echo "look $look"; [ -z "$NOROOM" ] || echo "room $NOROOM"; } > $HM/install_failed
}
fail()
{
    sd_ok || LOST=1                             # before anything else: it may be back in a moment
    log "ERROR: $*"
    stage_clean
    rm -rf $DRV
    stock_close
    if [ -z "$LOST" ]; then fail_note
    else log "la SD se fue durante la instalacion: se repetira cuando vuelva"; fi
    sync
    return 1
}
# In stage_commit, which does not need the card any more: nothing is thrown away, the next start finishes it.
commit_fail()
{
    log "ERROR: $* (lo ya copiado se guarda: se termina en el proximo arranque)"
    rm -rf $DRV
    stock_close
    ! sd_ok || fail_note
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
    [ "$(cat $TMPD/install.lock/pid 2>/dev/null)" != $$ ] || return 0      # already ours ("boot", sd_early)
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
install_unlock() { [ "$(cat $TMPD/install.lock/pid 2>/dev/null)" != $$ ] || rm -rf $TMPD/install.lock; }
# An installation before the player starts holds the start for up to a minute with nothing but the logo on the
# screen: hibyboot (src/hibyboot.c) keeps its animation going, with "Installing ByOS" and a bar that follows the
# percentage in $PROGF, until that file is gone. Firmware of before 1.2.8: the animation ends as it always did.
PROGF=${HIBYOS_PROGF:-/tmp/hibyos_boot_install}
SPLASH=
prog() { [ -z "$SPLASH" ] || echo $1 > $PROGF; }
splash_on()
{
    SPLASH=1; prog 2
    # it stops by itself 32 s after the start: a card that took longer finds only the logo
    { [ ! -x $ROOTBIN/hibyboot ] || pidof hibyboot || exec $ROOTBIN/hibyboot; } </dev/null >/dev/null 2>&1 &
}
splash_off() { SPLASH=; rm -f $PROGF; }
# 0 the player has to restart: installed, or left for the next start (LEFT); 1 not installed (install_failed says it, if it
# was the payload's fault), 3 the card went away, 4 there is no room, 5 another installation is running
do_install()
{
    install_lock || return 5
    do_install_locked; r=$?
    rm -rf $TMPD/install.lock
    [ $r = 0 ] || [ -z "$FIN" ] || r=0
    [ $r = 0 ] || [ -z "$NOROOM" ] || r=4
    [ $r = 0 ] || [ -z "$LOST" ] || r=3
    return $r
}
OURS=' \(bin\|shell\|theme\|sys\|mirror\)/'                        # the files of a payload's list that are installed
# The list of files, in memory: whole lines of md5sum and nothing else, up to the last end of line, with what no
# payload lacks. (A copy to the card that was cut can leave a shorter list whose files are all right.)
man_ok()
{
    [ -s $MAN ] && [ -z "$(tail -c 1 $MAN)" ] &&
        awk 'NF != 2 || length($1) != 32 { bad = 1 }
             $2 == "VERSION" || $2 == "bin/hibyshell" { n++ }
             $2 ~ /^theme\// { t = 1 }
             END { exit !(n == 2 && t && !bad) }' $MAN
}
# Every file of the payload against that list. If the card is taken away meanwhile it is let go at once: the computer
# that has it now must not find it still open here.
card_sum()
{
    (cd $PL && exec md5sum -c $MAN) >/dev/null 2>&1 &
    p=$!
    while kill -0 $p 2>/dev/null; do sd_ok || { LOST=1; kill $p 2>/dev/null; }; sleep 0.2; done
    wait $p
}
# Everything this version installs, one line per file: md5|path under $HM|where it comes from|mode. If files have to be
# replaced one by one and it stops half way, the newer of the two installers has to be the one in place: sys/ goes first,
# or the last when the payload brings an older one. A theme file that the mirror home replaces is that one, while the
# mirror home is on. One awk for all of it: a few processes per file were most of the time of an installation.
plan()
{
    sysp=1; [ "$(sys_rev $PL/sys/hibyos_install.sh)" -ge $MYREV ] || sysp=3
    mir=0; [ -n "$MIRROR_PNG" ] && [ -f $HM/mirror_on ] && [ -f $TH/$MIRROR_PNG ] && mir=1
    awk -v sysp=$sysp -v mir=$mir -v th=$HOMETH -v bak="$MIRROR_PNG" '
        function add(s, d, f, m) { n++; S[n] = s; D[n] = d; F[n] = f; M[n] = m }
        NF < 2 || $2 ~ /\.\./ { next }
        {
            f = $2; d = ""; m = ""
            if (f == "bin/hibymod_disp.so") { d = "preload/hibymod_disp.so"; m = 644 }
            else if (f ~ /^bin\//) { d = "shell/" substr(f, 5); m = (f == "bin/cacert.pem") ? 644 : 755 }
            else if (f ~ /^sys\//) { d = f; m = 644 }
            else if (f ~ /^(shell|theme)\//) d = f
            else if (f ~ /^mirror\//) { x = substr(f, 8); d = "payload_mirror/" x; ms[x] = $1; mf[x] = dir "/" f }
            if (d == "") next
            add($1, d, dir "/" f, m)
            # the home without the launcher (hiby_player.sh uses it if the launcher does not start): the
            # normal icons and view of the theme, kept apart because the mirror home replaces them
            if (bak == "") next
            if (f ~ ("^theme/litegui/" th "/launcher/[^/]*[.]png$")) { x = f; sub(/^.*\//, "", x); add($1, "mirror_bak/" x, dir "/" f, "") }
            if (f == ("theme/layout/" th "/launcher/hiby_launcher_apps.view")) add($1, "launcher_view.bak", dir "/" f, "")
        }
        END {
            for (p = 1; p <= 3; p++) for (i = 1; i <= n; i++) {
                if (((D[i] ~ /^sys\//) ? sysp : 2) != p || (D[i] in seen)) continue
                seen[D[i]] = 1; x = substr(D[i], 7)
                if (mir && D[i] ~ /^theme\// && (x in ms)) { S[i] = ms[x]; F[i] = mf[x] }
                print S[i] "|" D[i] "|" F[i] "|" M[i]
            }
        }' dir=$PL $MAN dir=$DRV/files $DRV/made > $DRV/plan
}
free_kb() { f=$(df -k $DATA 2>/dev/null | awk 'NR == 2 { print $4 }'); echo ${f:-0}; }
do_install_locked()
{
    LOST=; NOROOM=; FIN=; LEFT=
    stage_finish || stage_clean                 # (what failed twice is done again from the beginning)
    NEWV=$(sd_ver)
    OLDV=$(installed_ver)
    if [ -n "$FIN" ] && { [ -z "$NEWV" ] || [ "$NEWV" = "$OLDV" ]; }; then return 0; fi         # that was it
    log "instalando ByOS $NEWV (instalada: ${OLDV:-ninguna})"
    sync                                        # nothing of ours still to be written to a card that may be lent
    mkdir -p $HM || { fail "no puedo crear $HM"; return 1; }
    rm -rf $DRV; mkdir -p $DRV/files $DRV/derive || { fail "no puedo escribir en $TMPD"; return 1; }
    MAN=$DRV/manifest
    cp $PL/MANIFEST.md5 $MAN 2>/dev/null || { fail "falta MANIFEST.md5"; return 1; }
    man_ok && card_sum && [ -n "$NEWV" ] && [ "$(sd_ver)" = "$NEWV" ] || { fail "payload danado o incompleto en la SD (vuelve a copiar la carpeta ByOS)"; return 1; }
    [ "$(pl_model)" = $MODEL ] || { fail "este payload es para otro reproductor ($(pl_model)), no para este ($MODEL): no se instala nada"; return 1; }
    prog 10

    # derived files (derive/): the recipes copied to memory, the files built and checked in $DRV
    RCP=$DRV/derive
    if in_man derive/INDEX; then
        grep ' derive/' $MAN > $DRV/recipes
        cp $PL/derive/* $RCP/ 2>/dev/null
        (cd $DRV && md5sum -c $DRV/recipes >/dev/null 2>&1) || { fail "no se pudo leer derive/ de la SD"; return 1; }
    fi
    stock_open || { fail "tema de fabrica no disponible"; return 1; }
    derive_prepare || { fail "this payload does not fit the firmware of this player (see the lines above); nothing was changed"; return 1; }
    (cd $DRV/files && find . -type f | sed 's#^\./##' | xargs -r md5sum) > $DRV/made && [ "$(wc -l < $DRV/made)" = "$(nfiles $DRV/files)" ] ||
        { fail "no puedo escribir en $TMPD"; return 1; }
    prog 15

    # what this version installs, and which of it is not there already
    plan; np=$(wc -l < $DRV/plan)
    [ $np -ge $(($(grep -c "$OURS" $MAN) + $(wc -l < $DRV/made))) ] || { fail "lista de ficheros incompleta"; return 1; }
    [ -z "$MIRROR_PNG" ] || grep -q '|launcher_view.bak|' $DRV/plan || { fail "launcher_view.bak"; return 1; }
    awk -F'|' '{ print $1 "  " $2 }' $DRV/plan > $DRV/want
    cut -d'|' -f2 $DRV/plan > $DRV/own
    [ "$OLDV" != "$NEWV" ] || for s in $ALLSUBS; do rm -f $TH/$s/.hibyos_complete; done       # a repair: the factory's files too
    (cd $HM && LC_ALL=C md5sum -c $DRV/want 2>/dev/null) | sed -n 's/: OK$//p' > $DRV/same
    awk -F'|' 'k { same[$0] = 1; next } !($2 in same)' k=1 $DRV/same k=0 $DRV/plan |
        while IFS='|' read -r s d f m; do e=0; [ ! -e "$HM/$d" ] || e=1; echo "$s|$d|$f|$m|$e"; done > $DRV/chg
    [ "$(wc -l < $DRV/want)" = $np ] && [ $(($(wc -l < $DRV/same) + $(wc -l < $DRV/chg))) = $np ] || { fail "no puedo escribir en $TMPD"; return 1; }
    SUBS=$(for s in $ALLSUBS; do if grep -q "|theme/$s/" $DRV/plan; then printf '%s ' $s; fi; done)
    prog 20

    # room: all the new files next to the old ones; or, one by one, the files that are new, the running ones (the old
    # copy is only freed when the player restarts) and the biggest of the rest. Plus the factory theme if it is not
    # there yet and 1 MB.
    true > $DRV/ls
    [ ! -s $DRV/chg ] || cut -d'|' -f3 $DRV/chg | xargs ls -ln > $DRV/ls 2>/dev/null
    set -- $(awk -v run="$RUN" '
        k { i = split($0, a, " "); size[a[i]] = a[5]; next }
        {
            split($0, c, "|")
            if (!(c[3] in size)) bad = 1
            kb = int((size[c[3]] + 2047) / 1024); all += kb
            if (c[5] == 0 || (run != "" && c[2] ~ /^(shell\/hiby|preload\/)/)) one += kb
            else if (kb > big) big = kb
        }
        END { if (bad) print "x x"; else print all + 0, one + big }' k=1 $DRV/ls k=0 $DRV/chg)
    [ "$1" != x ] && [ -n "$2" ] || { fail "no se pudieron leer los ficheros de la SD"; return 1; }
    base=1024
    for s in $SUBS; do [ -d $TH/$s ] || base=$((base + $(du -sk $STOCK/$s | cut -f1))); done
    avail=$(free_kb)
    if [ $avail -le $(($1 + base)) ] && [ -z "$RUN" ] && [ -d $HM/fast ]; then
        # before the player starts nobody uses the copy of it that S95hibymod keeps there (and makes again)
        rm -rf $HM/fast; sync; avail=$(free_kb)
        log "poco sitio: la copia rapida del reproductor se quita (se vuelve a hacer sola); hay $avail KB"
    fi
    whole=1; [ $avail -gt $(($1 + base)) ] || whole=
    if [ -z "$whole" ] && [ -n "$RUN" ] && at_boot_ask "$NEWV"; then
        log "poco sitio con el reproductor en marcha ($avail KB de $(($1 + base))): ByOS $NEWV se instala en el proximo arranque, antes del reproductor"
        rm -rf $DRV; stock_close; LEFT=1
        return 0
    fi
    [ -n "$whole" ] || [ $avail -gt $(($2 + base)) ] ||
        { NOROOM=$(($2 + base)); fail "sin espacio en $DATA: hay $avail KB, hacen falta $NOROOM KB"; return 1; }

    # 1. tema: copia completa de fabrica de cada sub del payload (nuestros ficheros van encima)
    for s in $SUBS; do
        theme_base $s || { fail "no se pudo copiar el tema de fabrica $s"; return 1; }
    done
    prog 40

    # 2. the new files next to the installed ones (or in their place, one by one)
    mkdir -p $STG && { echo "$NEWV"; echo "$OLDV"; echo "$SUBS"; } > $STG/info && [ "$(wc -l < $STG/info)" = 3 ] &&
        cp $DRV/want $STG/want && cmp -s $DRV/want $STG/want && stage_names && sync || { fail "no puedo escribir en $STG"; return 1; }
    [ -n "$whole" ] || { log "poco sitio ($avail KB): los ficheros se cambian de uno en uno"; rm -f $HM/payload_version; sync; }
    total=$(wc -l < $DRV/chg); n=0; pair=
    while IFS='|' read -r s d f m e; do
        n=$((n + 1)); case $n in *[05]) prog $((40 + n * 48 / total)) ;; esac
        w=$HM/$d
        [ -d "${w%/*}" ] || mkdir -p "${w%/*}"
        # (one by one: the installer and the list that vouches for it go to their place together, when both are here)
        case "$pair$d" in 1sys/*) ;; 1*) pair=; stage_put '^sys/' || { fail "no se pudo poner en su sitio el instalador"; return 1; } ;; esac
        cp "$f" "$w.new" 2>/dev/null || { fail "no se pudo copiar $d"; return 1; }
        [ "$m" != 755 ] || chmod 755 "$w.new"
        [ "$m" != 644 ] || chmod 644 "$w.new"
        [ -z "$whole" ] || continue
        [ "$(md5sum < "$w.new" | cut -d' ' -f1)" = "$s" ] || { fail "no se pudo copiar $d"; return 1; }
        case "$d" in sys/*) pair=1; continue ;; esac
        mv -f "$w.new" "$w" || { fail "no se pudo copiar $d"; return 1; }
    done < $DRV/chg
    if [ -n "$whole" ]; then
        awk -F'|' '{ print $1 "  " $2 ".new" }' $DRV/chg > $DRV/new
        [ ! -s $DRV/new ] || (cd $HM && md5sum -c $DRV/new >/dev/null 2>&1) || { fail "lo copiado no coincide con el payload"; return 1; }
        sync; true > $STG/ready || { fail "no puedo escribir en $STG"; return 1; }
        sync
    fi
    prog 90
    stage_commit || { sleep 2; stage_commit; } || return 1

    # wallpapers to /Pictures of the card (only the missing ones): nothing depends on them
    for f in $PL/Pictures/*; do
        [ -f "$f" ] && sd_ok || continue
        [ -d $SDM/Pictures ] || mkdir $SDM/Pictures 2>/dev/null
        [ -e "$SDM/Pictures/${f##*/}" ] || cp "$f" $SDM/Pictures/ 2>/dev/null
    done
    prog 96
    return 0
}
# From here on without the card. Every step can be repeated: "boot" does it all again if the power was cut in the middle
# or something failed. The order counts: the lists of the old version are kept until the end, and the last thing to change
# is the installer itself.
# The names of its files, in memory and counted: when there is no room left a list is written short without any error, and
# these say which of the installed files are left over (all of them, for an empty one).
stage_names()   # -> $TMPD/all, and how many in NW
{
    NW=$(grep -c '^[0-9a-f]\{32\}  [^ ]' $STG/want); cut -c35- $STG/want > $TMPD/all
    [ "${NW:-0}" -gt 0 ] && [ "$(grep -c . $TMPD/all)" = "$NW" ]
}
stage_put()     # arguments for grep: the files of the list it lets through, from NAME.new to their place
{
    grep "$@" $TMPD/all | while read -r d; do [ ! -f "$HM/$d.new" ] || mv -f "$HM/$d.new" "$HM/$d" || exit 1; done
}
NOFILES='-e ^payload_mirror/ -e ^mirror_bak/ -e ^launcher_view.bak$'      # installed, but not in payload_files
stage_commit()
{
    [ -s $STG/info ] && [ -s $STG/want ] && stage_names || { commit_fail "falta la lista de la instalacion"; return 1; }
    { read -r NEWV; read -r OLDV; IFS= read -r SUBS; } < $STG/info
    grep -v $NOFILES $TMPD/all > $TMPD/files
    [ $(($(grep -c . $TMPD/files) + $(grep -c $NOFILES $TMPD/all))) = $NW ] && grep -qx shell/hibyshell $TMPD/files &&
        cp $TMPD/files $STG/files && cmp -s $TMPD/files $STG/files || { commit_fail "no se pudo escribir la lista de ficheros"; return 1; }
    rm -f $HM/payload_version; sync             # any installer, an old one too, sees an installation to repeat
    stage_put -v '^sys/' || { commit_fail "no se pudieron poner en su sitio los ficheros"; return 1; }
    # files of the version before that this one does not have: the firmware's own comes back
    true > $TMPD/leftover
    if [ -f $HM/payload_files ]; then
        [ -n "$STOCK" ] || stock_open || { commit_fail "tema de fabrica no disponible"; return 1; }
        awk 'k { new[$0] = 1; next } !($0 in new)' k=1 $TMPD/files k=0 $HM/payload_files > $TMPD/leftover
        while read -r d; do
            case "$d" in
                *..*) ;;
                theme/*) r=${d#theme/}
                         if [ -f "$STOCK/$r" ]; then cp -p "$STOCK/$r" "$TH/$r"; else rm -f "$TH/$r"; fi ;;
                shell/*|preload/*) rm -f "$HM/$d" ;;
            esac
        done < $TMPD/leftover
    fi
    [ -z "$STOCK" ] || stock_close
    (cd $HM && find payload_mirror mirror_bak -type f 2>/dev/null) > $TMPD/leftover.m
    awk 'k { new[$0] = 1; next } !($0 in new)' k=1 $TMPD/all k=0 $TMPD/leftover.m | while read -r d; do rm -f "$HM/$d"; done
    rm -f $TMPD/leftover.m

    # 3. the home: its picture, and the mirror of the launcher
    # (mirror_on is never away if it is going to be back: a shell that is running takes that for a first start, and
    # restarts the player to finish it: first_setup_tick in src/hibyshell.c)
    mirror_draw
    mirror_ready || rm -f $HM/mirror_on
    mirror_apply || { commit_fail "no se pudo aplicar el inicio espejo"; return 1; }

    # 4. capturas de apps del launcher: se regeneran (la interfaz puede haber cambiado)
    [ "$OLDV" = "$NEWV" ] || rm -rf $HM/shell/cache

    # 5. libreria de pantalla: preload_ok solo en la primera instalacion (la libreria ya esta en su
    #    sitio y comprobada) y si no se ha desactivado (orden SIN_LAUNCHER)
    if [ -z "$OLDV" ] && [ ! -f $DATA/.hibymod_nopreload ] && [ -f $HM/preload/hibymod_disp.so ]; then touch $HM/preload_ok; fi

    # 6. the installer (all the rest is on the flash by then: if the power goes off between its two files, the next start
    # is of the firmware's own installer, which may not know $STG), the lists and, the last, the version
    sync
    stage_put '^sys/' || { commit_fail "no se pudo poner en su sitio el instalador"; return 1; }
    while read -r d; do case "$d" in *..*) ;; sys/*) rm -f "$HM/$d" ;; esac; done < $TMPD/leftover
    mv -f $STG/files $HM/payload_files && echo "$SUBS" > $HM/payload_subs && sync &&
        echo "$NEWV" > $HM/payload_version && [ "$(installed_ver)" = "$NEWV" ] ||
        { rm -f $HM/payload_version; commit_fail "no se pudo escribir la version"; return 1; }
    rm -f $HM/install_nowait $HM/install_failed $ATB
    sync
    rm -rf $STG $DRV $TMPD/all $TMPD/files $TMPD/leftover
    log "ByOS $NEWV instalado ($(du -sk $HM/shell $HM/preload $TH 2>/dev/null | awk '{s+=$1} END{print s}') KB)"
    return 0
}
# An installation that stopped after "ready": everything was already here, so it is finished now, without the card. If it
# did not get that far, what it left is removed (the version there was has not been touched).
stage_finish()  # 1 = it could not be finished this time either; all of it is still there
{
    [ -d $STG ] || return 0
    if [ -f $STG/ready ] && [ "$(installed_ver)" != "$(ver_of $STG/info)" ]; then
        stage_whole; wr=$?
        case $wr in
          0) log "la instalacion de ByOS $(ver_of $STG/info) se corto al final: se termina ahora"
             stage_commit || return 1
             FIN=1 ;;
          2) log "ERROR: no puedo escribir en $TMPD"; return 1 ;;
          *) log "restos de una instalacion de ByOS $(ver_of $STG/info): se quitan" ;;
        esac
    fi
    stage_clean
}
stage_resume()  # "boot"
{
    [ -d $STG ] || return 0
    install_lock || return 0
    count_off "$(ver_of $STG/info)"
    stage_finish
    count_on
    install_unlock
}

# hiby_player.sh counts every start as a failed one before it calls "boot", and that is taken back when the player is up.
# While ByOS is being installed it must not count: after a power cut now the next start would be the second, and with two
# sys/ is not used (sys_ok): the installer in charge would be the one of the firmware, and one of before rev 9 knows
# nothing of $STG. At most three times in a row for the same version: an installation that always takes the player down
# has to end in safe mode.
BFC=$FLAGS/.hibymod_bootfail
BFN=
count_set() { echo $1 > $BFC.new && mv -f $BFC.new $BFC; sync; }
count_off()     # VERSION
{
    n=$(cat $BFC 2>/dev/null); case "$n" in ''|0|*[!0-9]*) return 0 ;; esac
    k=0; [ "$(ver_of $HM/boot_tries)" != "$1" ] || k=$(sed -n 2p $HM/boot_tries)
    case "$k" in ''|*[!0-9]*) k=0 ;; esac
    [ $k -lt 3 ] || return 0
    mkdir -p $HM && { echo "$1"; echo $((k + 1)); } > $HM/boot_tries || return 0
    count_set $((n - 1)); BFN=$n
}
count_on() { [ -n "$BFN" ] || return 0; count_set $BFN; BFN=; rm -f $HM/boot_tries; }

# With the cable in, HiBy's player lends the card to the computer some seconds after S95hibymod sees it: no time to install.
# And while the player runs there may be no room: its quick copy (fast/) and the programs that are replaced keep theirs.
# The player is restarted with a note, and "boot" mounts the card itself and installs before the player starts, when there
# is nobody to take it away. At most twice for the same version, and never for one that has failed: then as without the
# cable.
ATB=$HM/at_boot
usb_in() { [ "$(cat ${HIBYOS_USB:-/sys/class/power_supply/usb/online} 2>/dev/null)" = 1 ]; }
player_up() { if [ -n "$HIBYOS_HM" ]; then [ "${HIBYOS_PLAYER:-1}" = 1 ]; else pidof hiby_player >/dev/null 2>&1; fi; }
at_boot_ask()   # VERSION (after pending: FV)
{
    # the installer of that start has to know the note
    [ "$(sys_rev $SYSD/hibyos_install.sh)" -ge 9 ] || [ "$(sys_rev $ROOTBIN/hibyos_install.sh)" -ge 9 ] || return 1
    n=0; [ "$(ver_of $ATB)" != "$1" ] || n=$(sed -n 2p $ATB)
    case "$n" in ''|*[!0-9]*) n=0 ;; esac
    [ $n -lt 2 ] && [ "$FV" != "$1" ] || return 1
    { echo "$1"; echo $((n + 1)); echo go; } > $ATB.new && mv -f $ATB.new $ATB && sync
}
at_boot_take()  # 0 = it was asked for. The note is used up before anything is tried
{
    [ -f $ATB ] && [ "$(sed -n 3p $ATB)" = go ] || return 1
    sed 3d $ATB > $ATB.new && mv -f $ATB.new $ATB; sync
}
# The card is here to stay: with the cable in, only after some seconds without going away.
sd_settled()
{
    usb_in || return 0
    i=0; while [ $i -lt $((${HIBYOS_SETTLE:-6} * 2)) ]; do sd_ok || return 1; sleep 0.5; i=$((i + 1)); done
    sd_ok
}
# The newest installer does the job: the payload's own if it is newer than this one, checked against its list and run from
# memory. (Until rev 9 a payload was always installed by the installer of the version before.)
hand_over()     # the arguments of this run
{
    [ "$HIBYOS_SELF" != card ] && [ -z "$HIBYOS_NO_OVERRIDE" ] || return 0
    new=$PL/sys/hibyos_install.sh
    [ "$(sys_rev $new)" -gt $MYREV ] || return 0
    want=$(awk '$2 == "sys/hibyos_install.sh" { print $1; exit }' $PL/MANIFEST.md5 2>/dev/null)
    [ ${#want} = 32 ] && [ "$(md5sum < $new 2>/dev/null | cut -d' ' -f1)" = "$want" ] || return 0
    log "sigue el instalador que trae ByOS $(sd_ver) (rev $(sys_rev $new); este es rev $MYREV)"
    export HIBYOS_SELF=card
    run_from_ram $new "$@"
    export HIBYOS_SELF=sys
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
    cp $PL/MANIFEST.md5 $TMPD/verify.man || return 2
    rm -f $TMPD/verify.idx; [ ! -f $PL/derive/INDEX ] || cp $PL/derive/INDEX $TMPD/verify.idx || return 2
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
        }' $TMPD/verify.man > $TMPD/verify.md5 || return 2
    nf=$(wc -l < $TMPD/verify.md5)
    [ $nf -ge "$(grep -c "$OURS" $TMPD/verify.man)" ] || { log "verify: no puedo escribir en $TMPD"; return 2; }
    (cd $HM && md5sum -c $TMPD/verify.md5 2>&1) | grep -v ': OK$' | grep -v '^md5sum:' | sed 's/: [^:]*$//' > $TMPD/verify.bad
    # 2. derived files
    if [ -f $TMPD/verify.idx ]; then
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
        done < $TMPD/verify.idx
        [ -z "$STOCK" ] || stock_close
        rm -rf $DRV $TMPD/verify.seen
    fi
    rm -f $TMPD/verify.man $TMPD/verify.idx
    nb=$(wc -l < $TMPD/verify.bad)
    if ! sd_ok; then log "verify: la SD se fue: sin terminar"; rm -f $TMPD/verify.md5 $TMPD/verify.bad; return 2; fi
    if [ "$nb" -gt 0 ]; then
        log "verify: ByOS $(sd_ver): $nb de $nf ficheros no coinciden con la SD: $(head -n 5 $TMPD/verify.bad | tr '\n' ' ')"
        rm -f $TMPD/verify.md5 $TMPD/verify.bad
        return 1
    fi
    echo end >> $TMPD/verify.bad 2>/dev/null            # (nothing in that list because nothing can be written there?)
    [ -s $TMPD/verify.bad ] || { log "verify: no puedo escribir en $TMPD"; return 2; }
    log "verify: ByOS $(sd_ver): los $nf ficheros coinciden con la SD"
    rm -f $TMPD/verify.md5 $TMPD/verify.bad
    return 0
}

# hay que instalar? (version de la SD distinta, y que no haya fallado ya tres veces tal como esta, ni falte sitio)
pending()
{
    v=$(sd_ver)
    [ -n "$v" ] || return 1
    [ "$v" = "$(installed_ver)" ] && return 1
    failed_info
    [ "$v" = "$FV" ] && [ "${FR:-1}" = "$MYREV" ] || return 0
    if [ -n "$FS" ]; then
        [ $(free_kb) -le $FS ] || return 0
        no="necesita $FS KB libres"
    else
        [ $FN -ge 3 ] && { [ -z "$FL" ] || [ "$FL" = "$(pl_look)" ]; } || return 0
        no="ya fallo antes"
    fi
    [ -f $TMPD/install_failed_logged ] || { log "ByOS $v $no: no se reintenta (hibyos_install.sh install para forzar)"; touch $TMPD/install_failed_logged; }
    return 1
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
# HiBy's kernel cannot compact memory (CONFIG_COMPACTION off), so a first installation ends without a block and
# restarts the player once (boot, below). Holding the device open while copying does not help: the kernel breaks the
# block up as soon as it is given back (VM 25-12).
mem_settle()
{
    sync
    echo 3 > /proc/sys/vm/drop_caches 2>/dev/null
    [ -w /proc/sys/vm/compact_memory ] && echo 1 > /proc/sys/vm/compact_memory 2>/dev/null
    log "memoria liberada antes del reproductor ($(awk '/MemFree/ {print $2}' /proc/meminfo) KB libres, $(big_free) bloques de 8 MiB)"
}
# Restart, not power off: a plain "reboot" switches these players off. hibyguard restarts through
# the watchdog it holds when asked (guard_reboot), or by itself if none is running yet; without the guard, the
# watchdog is armed here and not fed (not enough with HiBy's kernel: its driver sets no time when it is only opened,
# and 45 s later nothing has happened). "reboot" only as the last resort.
restart_player()
{
    # the PC simulation (tools/simtest_install.sh sets HIBYOS_HM) must never restart the PC
    if [ -n "$HIBYOS_HM" ]; then log "simulacion: reinicio omitido"; return 0; fi
    sync
    if pidof hibyguard >/dev/null 2>&1; then
        mkdir -p $TMPD 2>/dev/null; : > $TMPD/guard_reboot; sleep 45   # the guard takes this start back (wd_reboot)
    elif [ -x $HM/shell/hibyguard ]; then
        $HM/shell/hibyguard reboot </dev/null >/dev/null 2>&1 & sleep 45   # the one just installed: the same, by itself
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
    adb_back
    stage_resume
    clean_partial
    userini_guard
    dark_theme
    [ -n "$MIRROR_PNG" ] && [ -f $TH/$MIRROR_PNG ] && [ ! -f $HM/mirror_on ] && mirror_apply
    stock_binds
    asked=; ! at_boot_take || asked=$(ver_of $ATB)
    if ! sd_ok; then
        # instalado: no se espera a la SD; si hay una version nueva, la instala S95hibymod en
        # cuanto se monte la SD (y reinicia), salvo que se dejara para este arranque (at_boot). Sin
        # instalar y sin tarjeta la ultima vez: solo si ahora hay una puesta
        if [ -n "$asked" ]; then WAIT=5
        elif [ -n "$(installed_ver)" ]; then exit 0; fi
        [ -f $HM/install_nowait ] && [ ! -b $SDDEV ] && exit 0
        install_lock || exit 0
        adb_note
        i=0
        while [ $i -lt $((WAIT * 2)) ] && ! sd_ok && ! sd_early; do sleep 0.5; i=$((i + 1)); done
        if ! sd_ok; then
            rm -rf $TMPD/install.lock
            if [ -z "$(installed_ver)" ]; then
                mkdir -p $HM && touch $HM/install_nowait
                log "sin SD tras ${WAIT} s: ByOS no instalado (se instalara al montarse la SD)"
            else log "sin SD tras ${WAIT} s: la version nueva se instalara al montarse la SD"; fi
            adb_watch
            exit 0
        fi
    fi
    sd_migrate
    # (the same version again, if that is what was asked for: a repair)
    if pending || { [ -n "$asked" ] && [ "$asked" = "$v" ] && [ "$FV" != "$v" ]; }; then
        adb_note
        splash_on
        count_off "$v"
        do_install
        count_on
        stock_binds                              # (a first installation: it was not there above)
        sd_release
        mem_settle
        prog 100
        # no 8 MiB block left and no way to make one: the player would never draw (HiBy logo for
        # good). The install is complete; the next boot starts with clean memory and installs nothing.
        if [ "$(big_free)" = 0 ] && [ ! -w /proc/sys/vm/compact_memory ] && [ -n "$(installed_ver)" ]; then
            log "sin bloque de 8 MiB para la pantalla tras instalar: reinicio"
            restart_player
        fi
        splash_off
    elif [ -z "$(installed_ver)" ] && [ ! -f $PL/VERSION ]; then
        mkdir -p $HM && [ ! -f $HM/install_nowait ] && touch $HM/install_nowait && log "no hay ByOS/payload en la SD"
    fi
    sd_release
    install_unlock
    adb_watch
    exit 0
    ;;
  late)
    sd_ok || exit 1
    sd_migrate
    pending || exit 1
    install_lock || exit 1
    pending || { install_unlock; exit 1; }       # (another one that has just finished)
    s95=; case "$(tr '\000' ' ' < /proc/$PPID/cmdline 2>/dev/null)" in *S95hibymod*) s95=1 ;; esac
    if [ -n "$s95" ] && usb_in && at_boot_ask "$v"; then
        log "cable puesto: la SD se va a prestar al ordenador; ByOS $v se instala en el proximo arranque, antes del reproductor (reinicio)"
        install_unlock
        restart_player
        exit 1
    fi
    sd_settled || { install_unlock; log "ByOS $v: la SD se ha prestado al ordenador; se instalara cuando vuelva"; exit 3; }
    hand_over "$@"
    DRAW_WHEN=next; RUN=1
    do_install; r=$?
    [ $r = 0 ] || exit $r
    # S95hibymod follows a 0 with a plain "reboot", which switches the R3 II off: restart it from here
    [ -z "$s95" ] || restart_player
    exit 0
    ;;
  install)
    sd_ok || { echo "SD no montada"; exit 1; }
    sd_migrate
    [ -f $PL/VERSION ] || { echo "no hay $PL/VERSION"; exit 1; }
    hand_over "$@"
    rm -f $HM/install_failed
    DRAW_WHEN=next; ! player_up || RUN=1        # (the recovery installs before the player starts)
    do_install; r=$?
    [ $r = 0 ] || exit $r
    if [ -n "$LEFT" ]; then echo "reinicia: ByOS $NEWV se instala al arrancar, antes del reproductor"
    else echo "reinicia para usar ByOS $(installed_ver)"; fi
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
