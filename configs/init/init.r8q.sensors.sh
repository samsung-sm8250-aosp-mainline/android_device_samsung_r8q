#!/vendor/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#

sensors=/mnt/vendor/persist/sensors
registry=$sensors/registry
config=/vendor/etc/hexagonrpcd-root/sensors/sns_reg.conf

if [ ! -d "$registry/registry" ]; then
    echo "r8q: missing SLPI registry in persist" > /dev/kmsg
    exit 1
fi

# Give hexagonrpcd access through the temporary persist overlay.
chgrp system "$sensors" || exit 1
chmod g+rx "$sensors" || exit 1
chgrp -R system "$registry" || exit 1
chmod -R g+rX "$registry" || exit 1

if [ -L "$config" ]; then
    for source in "$registry/sns_reg_config" "$registry/registry/sns_reg_config"; do
        if [ -s "$source" ]; then
            ln -sf "$source" /mnt/vendor/sns_reg.conf
            break
        fi
    done
fi

if [ ! -s "$config" ]; then
    echo "r8q: missing sns_reg_config in vendor and persist" > /dev/kmsg
    exit 1
fi
