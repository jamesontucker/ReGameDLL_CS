#!/bin/bash
# srv.sh start <map> <so> "<cvars ;-separated>" | stop      my one bench server, port 27450 (~/prac/srv)
F=$HOME/prac; D=$F/srv; C=$D/cstrike; PORT=${PORT:-27450}
down() {
  [ -f $F/pid ] || return
  p=$(cat $F/pid)
  if [ -n "$p" ] && [ -d /proc/$p ] && [ "$(readlink /proc/$p/cwd)" = "$(readlink -f $D)" ]; then
    kill $p
    for i in 1 2 3 4 5 6 7 8; do [ -d /proc/$p ] || break; sleep 1; done
    [ -d /proc/$p ] && kill -9 $p
  fi
  : > $F/pid
}
down
[ "$1" = stop ] && exit 0
[ $(df --output=avail -m / | tail -1) -lt 1200 ] && { echo disk low; exit 1; }
MAP=$2; SO=$3; EX=$4
cp $SO $C/dlls/cs.so
rm -f $C/maps/de_dust2.lsp $C/maps/de_inferno.lsp
cat > $C/prac.cfg <<Y
hostname "prac"
log on
mp_logfile 1
mp_logdetail 3
sv_lan 1
bot_join_after_player 0
bot_quota 0
mp_timelimit 0
mp_maxrounds 0
mp_winlimit 0
mp_freezetime 1
mp_autoteambalance 0
mp_limitteams 0
bot_ls_plans 0
max_queries_sec 1000
max_queries_sec_global 10000
max_queries_window 1
Y
echo "$EX" | tr ";" "\n" | grep . >> $C/prac.cfg
: > $C/server.cfg
mkdir -p $F/old; [ -n "$(ls $C/logs)" ] && mv $C/logs/* $F/old/ 2>/dev/null
cd $D; export LD_LIBRARY_PATH=.
RP=pr$RANDOM$RANDOM; echo $RP > $F/rp; chmod 600 $F/rp
${PRE:+env LD_PRELOAD=$PRE} setsid nohup nice -n 5 ./hlds_linux -game cstrike -console -insecure -nomaster +ip 127.0.0.1 -port $PORT +sv_lan 1 +maxplayers ${MP:-16} +rcon_password $RP +exec prac.cfg +map $MAP > $F/srv.log 2>&1 < /dev/null &
echo $! > $F/pid
# (ready when the map's up and it answers: at most 60 s)
for i in $(seq 1 60); do grep -q "Started map" $F/srv.log 2>/dev/null && break; sleep 1; done
sleep 2
echo started $(cat $F/pid)
