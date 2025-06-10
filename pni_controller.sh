#!/bin/bash

THIS_SCRIPT=$(basename "$0")

. /etc/device.properties

if [ -f /etc/env_setup.sh ]; then
    . /etc/env_setup.sh
fi

log()
{
    echo "`/bin/timestamp` [$THIS_SCRIPT#$$]: ${FUNCNAME[1]}: $*" >> /opt/logs/netsrvmgr.log
}

declare "NW_DHCPv4_$ETHERNET_INTERFACE=udhcpc_interface@eth0.service"
declare "NW_DHCPv4_$WIFI_INTERFACE=udhcpc_interface@wlan0.service"

ipv4_deconfigure_dhcpip()
{
    DHCPv4_SERVICE=NW_DHCPv4_$1
    log "$1: systemctl stop ${!DHCPv4_SERVICE}"
    systemctl stop "${!DHCPv4_SERVICE}"
}

ipv4_configure_dhcpip()
{
    DHCPv4_SERVICE=NW_DHCPv4_$1
    log "$1: systemctl start ${!DHCPv4_SERVICE}"
    # We manually clear the IP Address for wifi; so need restart.
    # Whereas for Ethernet, we do full deconfigure when disconnected.
    # So the service wont be running. So just start is good enough.
    # We take this different approach to handle the pni_restart thats triggered by the Network-Reset (set wifi ON when it is already ON)
    if [ "$1" == "$WIFI_INTERFACE" ]; then
        systemctl restart "${!DHCPv4_SERVICE}"
    elif [ "$1" == "$ETHERNET_INTERFACE" ]; then
        systemctl start "${!DHCPv4_SERVICE}"
    fi
}

ipv4_configure_manualip()
{
    # identify ip settings file
    if [ "$1" == "$WIFI_INTERFACE" ]; then
        ip_settings_file="/opt/persistent/ip.wifi.0"
    else
        ip_settings_file="/opt/persistent/ip.eth0.0"
    fi
    [ ! -s $ip_settings_file ] && return 1

    # read ip settings file
    while IFS='=' read -r key val; do
        [[ $key = '#'* ]] && continue
        case "$key" in
            "ipaddress")    ip="$val" ;;
            "netmask")      mask="$val" ;;
            "gateway")      gw="$val" ;;
            "primarydns")   dns1="$val" ;;
            "secondarydns") dns2="$val" ;;
        esac
    done < $ip_settings_file

    ipv4_deconfigure_dhcpip "$1"

    # apply ip settings
    interface="$1"
    log "$1: ifconfig $interface $ip netmask $mask up"
    ifconfig "$interface" "$ip" netmask "$mask" up
    log "$1: route add default gw $gw dev $interface"
    route add default gw "$gw" dev "$interface"
    log "$1: writing nameservers $dns1, $dns2 to /tmp/resolv.dnsmasq.udhcpc"
    cat /dev/null > /tmp/ipsettings.nameservers
    [ -n "$dns1" ] && echo "nameserver $dns1" >> /tmp/ipsettings.nameservers
    [ -n "$dns2" ] && echo "nameserver $dns2" >> /tmp/ipsettings.nameservers
    cp /tmp/ipsettings.nameservers /tmp/resolv.dnsmasq.udhcpc
    return 0
}

ipv4_deconfigure_interface()
{
    ipv4_deconfigure_dhcpip "$1"
    flush_routes_and_addresses "$1" "-4"
    # cat /dev/null > /tmp/resolv.dnsmasq.udhcpc
}

ipv4_configure_interface()
{
    MIP_ENABLED="$(tr181 Device.DeviceInfo.X_RDKCENTRAL-COM_RFC.Feature.Network.ManualIPSettings.Enable 2>&1 > /dev/null)"
    [ "$MIP_ENABLED" == "true" ] && ipv4_configure_manualip "$1" && return 0
    ipv4_configure_dhcpip "$1"
}

ipv4_reconfigure_interface()
{
    log "$1: ipv4_deconfigure_interface"
    ipv4_deconfigure_interface "$1"
    log "$1: systemctl restart pni_controller.service"
    systemctl restart pni_controller.service
}

ipv6_deconfigure_interface()
{
    log "$1: sysctl -w net.ipv6.conf.$1.disable_ipv6=1"
    sysctl -w net.ipv6.conf."$1".disable_ipv6=1
}

ipv6_configure_interface()
{
    log "$1: sysctl -w net.ipv6.conf.$1.disable_ipv6=0"
    sysctl -w net.ipv6.conf."$1".disable_ipv6=0
}

flush_routes_and_addresses()
{
    ip_family="$2"
    log "$1 (ip_family $ip_family)"
    ip "$ip_family" route flush dev "$1" # remove all routes of specified "$ip_family" configured on passed interface
    ip "$ip_family" route flush cache    # for ipv4: no point, as per https://vincent.bernat.ch/en/blog/2017-ipv6-route-lookup-linux ("While IPv4 lost its route cache in Linux 3.6 (commit 5e9965c15ba8) ...")
    ip "$ip_family" addr flush dev "$1"  # for ipv4: addr flush also removes aliases/virtual interfaces
}

deconfigure_interface()
{
    ipv4_deconfigure_interface "$1"
    ipv6_deconfigure_interface "$1"
}

configure_interface()
{
    ipv6_configure_interface "$1"
    ipv4_configure_interface "$1"
    [ -n "$pid_ll_services" ] && kill "$pid_ll_services"    # kill any previously started instance
    [ "$PNI_ENABLED" != "true" ] || [ "$CONFIG_DISABLE_CONNECTIVITY_TEST" == "true" ] || [ -f "/tmp/disable_pni_connectivity_test" ] || test_connectivity "$1" 2000 15
}

# usage: test_connectivity <interface> <timeout_ms> <max_tries>
test_connectivity()
{
    log "$1: BEGIN (timeout=${2}ms, max tries=$3)"
    if /usr/bin/test_connectivity "$2" "$3"; then
        log "$1: PASS"
        return 0
    else
        log "$1: FAIL"
        return 1
    fi
}

set_interface_state()
{
    log "ip link set dev $1 $2"
    ip link set dev "$1" "$2"
}

wpa_supplicant_enable()
{
    log "$1 (IARM_event_sender WiFiInterfaceStateEvent $1)"
    IARM_event_sender WiFiInterfaceStateEvent "$1"
}

set_wifi_state()
{
    case "$1" in
        "up")   set_interface_state "$WIFI_INTERFACE" up;   wpa_supplicant_enable 1 ;;
        "down") set_interface_state "$WIFI_INTERFACE" down; wpa_supplicant_enable 0 ;;
    esac
}

try_ethernet()
{
    rm /tmp/wifi-on # for checkWiFiModule (called by /lib/rdk/zcip.sh (moca.service)) to return 0. otherwise, it returns 1 => zc gets tried on $WIFI_INTERFACE (instead of $ETHERNET_INTERFACE)
    set_interface_state "$ETHERNET_INTERFACE" up
    deconfigure_interface "$WIFI_INTERFACE"
    configure_interface "$ETHERNET_INTERFACE" || return 1
    [ "$PNI_ENABLED" != "true" ] || [ "$CONFIG_ALLOW_PNI_TO_DISABLE_WIFI" == "false" ] || set_wifi_state down || return 0
}

try_wifi()
{
    touch /tmp/wifi-on # for checkWiFiModule (called by /lib/rdk/zcip.sh (moca.service)) to return 1. otherwise, if eth is in, it returns 0 => zc gets tried on $ETHERNET_INTERFACE (instead of $WIFI_INTERFACE)
    set_wifi_state up
    deconfigure_interface "$ETHERNET_INTERFACE"
    configure_interface "$WIFI_INTERFACE" || return 1
}

# usage: try_interface <interface> <reason>
try_interface()
{
    log "$1 ($2)"
    begin="$(cut -d ' ' -f1 /proc/uptime)"
    case "$1" in
        "$ETHERNET_INTERFACE") try_ethernet; result=$? ;;
        "$WIFI_INTERFACE")     try_wifi;     result=$? ;;
    esac
    end="$(cut -d ' ' -f1 /proc/uptime)"
    log "$1 end, took $(dc "$end" "$begin" - p)s"
    return $result
}

enableIpv6Autoconf()
{
    interface=$1

    if [ -f  /lib/rdk/getRFC.sh ]; then
        . /lib/rdk/getRFC.sh SLAACSUPPORT
    fi

    if [ ! -d "/proc/sys/net/ipv6/conf/$interface" ]; then
        log "Interface $interface not yet created. Hence exiting.."
        exit 0
    fi

    log "RFC_ENABLE_SLAACSUPPORT:$RFC_ENABLE_SLAACSUPPORT"

    RFC_ENABLE_SLAACSUPPORT_L=`echo $RFC_ENABLE_SLAACSUPPORT | tr '[:upper:]' '[:lower:]'`
    if [ "x$RFC_ENABLE_SLAACSUPPORT_L" != "xfalse" ]; then
        log "SLAAC support is enabled WITHOUT RFC Check"
        sysctl -w "net.ipv6.conf.$interface.accept_ra=1"

        forwardingenabled=`sysctl -n "net.ipv6.conf.$interface.forwarding"`
        if [ "$forwardingenabled" = "1" ]; then
            # Flex2 specific
            sysctl -w "net.ipv6.conf.$interface.accept_ra=2"
        fi

        sysctl -w "net.ipv6.conf.$interface.autoconf=1"
        sysctl -w "net.ipv6.conf.$interface.accept_ra_defrtr=1"
        sysctl -w "net.ipv6.conf.$interface.use_tempaddr=2"
        sysctl -w "net.ipv6.conf.$interface.disable_ipv6=1"
        sysctl -w "net.ipv6.conf.$interface.disable_ipv6=0"
    else
        log "SLAAC support is Disabled via RFC"
    fi

}


if [ "$1" == "ipv4_reconfigure_interface" ]; then
    ipv4_reconfigure_interface "$2"
    exit $?
fi


if [ "$1" == "enableIpv6Autoconf" ]; then
    enableIpv6Autoconf "$2"
    exit $?
fi

# sleep 5 # delay to filter out ethernet glitches / fast link state transitions

if [ -f /tmp/ethernet_disallowed ] && [ -f /tmp/wifi_disallowed ]; then
    log "$ETHERNET_INTERFACE and $WIFI_INTERFACE are disallowed!"
    log "Stopping udhcpc services"
    ipv4_deconfigure_dhcpip $WIFI_INTERFACE
    ipv4_deconfigure_dhcpip $ETHERNET_INTERFACE

    set_interface_state "$ETHERNET_INTERFACE" down
    set_wifi_state down
    exit 0
elif [ -f /tmp/wifi_disallowed ]; then
    log "$WIFI_INTERFACE disallowed!"
    set_wifi_state down
    try_interface "$ETHERNET_INTERFACE" "$WIFI_INTERFACE is disallowed" # pni setting is irrelevant
elif [ -f /tmp/ethernet_disallowed ]; then
    log "$ETHERNET_INTERFACE disallowed!"
    set_interface_state "$ETHERNET_INTERFACE" down
    try_interface "$WIFI_INTERFACE" "$ETHERNET_INTERFACE is disallowed" # pni setting is irrelevant
elif [ "$(cat /sys/class/net/"$ETHERNET_INTERFACE"/carrier)" != "1" ]; then
    log "no carrier on $ETHERNET_INTERFACE!"
    try_interface "$WIFI_INTERFACE" "no carrier on $ETHERNET_INTERFACE" # pni setting is irrelevant
else
    log "try_interface hits else part!"
    [ -f /opt/persistent/pni_wifi ] && rm /opt/persistent/pni_wifi
    [ -f /tmp/pni_wifi ] && rm /tmp/pni_wifi
    set_wifi_state up
    try_interface "$ETHERNET_INTERFACE" "pni feature is not enabled"    # pni setting is irrelevant
fi

wait # for any restarted link local services to finish start up before exiting
systemctl restart dibbler.service

exit 0
