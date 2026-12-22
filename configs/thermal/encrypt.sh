#!/bin/sh
#
# SPDX-License-Identifier: Apache-2.0
#
# encrypt.sh [--check]: mi_thermald only reads its tables encrypted (AES-128-CBC, PKCS#7, the key also being the
# IV), so the .conf files installed from here are made from the .txt files next to them. Run this after editing
# a .txt file, with the key mi_thermald uses in THERMAL_KEY as 32 hex digits. With --check nothing is written:
# it fails if a .conf file is not what its .txt file encrypts to.
set -eu
: "${THERMAL_KEY:?set THERMAL_KEY to the key mi_thermald uses, as 32 hex digits}"
cd "$(dirname "$0")"
for txt in *.txt; do
    conf=${txt%.txt}.conf
    if [ "${1:-}" = --check ]; then
        openssl enc -d -aes-128-cbc -K "$THERMAL_KEY" -iv "$THERMAL_KEY" -in "$conf" | cmp -s - "$txt" ||
            { echo "$conf is not $txt encrypted" >&2; exit 1; }
    else
        openssl enc -aes-128-cbc -K "$THERMAL_KEY" -iv "$THERMAL_KEY" -in "$txt" -out "$conf"
    fi
done
