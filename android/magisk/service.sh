#!/system/bin/sh
# No APK is loaded in this boot process. Riox checks local consent and
# requests its own su grant before it can start an isolated display.
(
    until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 5; done
    until [ "$(am get-started-user-state 0)" = RUNNING_UNLOCKED ]; do sleep 5; done
    am start-foreground-service --user 0 -n org.cirnobox.riox/.Host --ez magisk_boot true
) &
