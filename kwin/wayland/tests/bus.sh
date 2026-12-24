# Sourced by the tests that run KDE applications: a session bus of the
# test's own (DCOP runs over the session bus), from which nothing may be
# started (no service directories).
# kwl_bus DIR: the bus in DIR, DBUS_SESSION_BUS_ADDRESS exported, its
# dbus-daemon KWL_BUS_PID (the test's cleanup kills it).
kwl_bus() {
  cat > "$1/bus.conf" <<CONF
<busconfig>
  <type>session</type>
  <listen>unix:path=$1/bus</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
CONF
  dbus-daemon --config-file="$1/bus.conf" --nofork --nopidfile > /dev/null 2>&1 &
  KWL_BUS_PID=$!
  export DBUS_SESSION_BUS_ADDRESS=unix:path=$1/bus
  for _ in $(seq 50); do [ -S "$1/bus" ] && break; sleep 0.1; done
}
