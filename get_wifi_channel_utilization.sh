#!/bin/bash

. /etc/device.properties

# Get wifi survey data to calculate the wifi channel utilization
iw dev $WIFI_INTERFACE survey dump | \
awk -F ':' '/frequency|channel active time/ {printf $2 ", "} /channel busy time/ {print $2}' | \
tr -d '\t[a-z][A-Z] ' | \
awk -F ',' '{if (NR > 1) printf ", "; printf "%s, %.2f", $1, $3/$2*100}'
