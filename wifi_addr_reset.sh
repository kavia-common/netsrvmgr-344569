#!/bin/bash

. /etc/include.properties

if [ "x$LOG_PATH" = "x" ]; then
	LOG_PATH="/opt/logs"
fi


THIS_SCRIPT=$(basename "$0")

log()
{
    echo "$(date '+%Y %b %d %H:%M:%S.%6N') [$THIS_SCRIPT#$$]: $*" >> $LOG_PATH/netsrvmgr.log
}

. /etc/device.properties

(/bin/busybox kill -STOP $$; /bin/busybox kill -CONT $$)

log "Flushing Address and routes"
ip addr flush dev $WIFI_INTERFACE scope global
ip route flush dev  $WIFI_INTERFACE
ip route flush cache


ip route add 224.0.0.0/4 dev $MOCA_INTERFACE

