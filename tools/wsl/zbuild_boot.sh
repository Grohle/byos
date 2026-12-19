set -e
. "$(dirname "$0")/fetch.sh"; zig_check   # pinned compiler: ziglang 0.17.1, see tools/wsl/fetch.sh
model_setup   # MODEL=r1: -DHM_MODEL_R1, output in bin_r1/ (tools/wsl/fetch.sh)
R=${R:-/mnt/c/Users/alber/Downloads/Hiby/hibymod}
S=$R/src
mkdir -p $R/$HM_BIN
~/hiby/venv/bin/python -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2 -O2 -static -s $HM_DEF -I$HOME/hiby/third -Wall -o $R/$HM_BIN/hibyboot $S/hibyboot.c
ls -la $R/$HM_BIN/hibyboot
