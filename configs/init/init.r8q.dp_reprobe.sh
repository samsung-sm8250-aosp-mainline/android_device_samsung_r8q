#!/vendor/bin/sh

for f in /sys/bus/i2c/drivers/max77705-usbc/*/dp_mode; do
    if [ -w "$f" ]; then
        echo reprobe > "$f"
    fi
done
