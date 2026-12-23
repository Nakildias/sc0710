#!/usr/bin/env bash
# Copyright (C) 2025-2026 Nakildias <nakildiaspro@gmail.com>
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Shared sc0710 shell helpers: module load/unload (zero-disruption PCI unbind
# + refcnt wait + rmmod), bind-state checks, firmware file paths and
# presence, card identification, and immutable-distro handling. Despite the
# historical name there is no firmware *logic* here — the driver programs the
# ECP5 itself at probe.
# Sourced by sc0710-cli.sh, build-and-load.sh and install-sc0710.sh — do not
# execute directly.

[[ -n "${SC0710_FIRMWARE_LIB_LOADED:-}" ]] && return 0
SC0710_FIRMWARE_LIB_LOADED=1

SC0710_DRV_NAME="${SC0710_DRV_NAME:-sc0710}"
SC0710_4K_PRO_SUBSYS="${SC0710_4K_PRO_SUBSYS:-1cfa:0012}"
SC0710_CAM_LINK_PRO_SUBSYS="${SC0710_CAM_LINK_PRO_SUBSYS:-1cfa:0011}"
SC0710_4K_PRO_FIRMWARE_FILE="${SC0710_4K_PRO_FIRMWARE_FILE:-SC0710.FWI.HEX}"
SC0710_CAM_LINK_PRO_FIRMWARE_FILE="${SC0710_CAM_LINK_PRO_FIRMWARE_FILE:-CAMLINKPRO.FWI.HEX}"
SC0710_FIRMWARE_FILE="${SC0710_FIRMWARE_FILE:-}"

# Self-contained SteamOS probe: sc0710-steamos-lib.sh is not always sourced
# alongside this file (the AUR package ships only the firmware lib).
sc0710_is_steamos_host() {
    local id id_like variant
    if [[ -r /etc/os-release ]]; then
        id=$(. /etc/os-release 2>/dev/null; printf '%s' "${ID:-}")
        id_like=$(. /etc/os-release 2>/dev/null; printf '%s' "${ID_LIKE:-}")
        variant=$(. /etc/os-release 2>/dev/null; printf '%s' "${VARIANT_ID:-}")
        [[ "$id" == "steamos" ]] && return 0
        [[ "$id_like" == *steamos* ]] && return 0
        [[ "$variant" == "steamdeck" ]] && return 0
    fi
    command -v steamos-readonly >/dev/null 2>&1 && return 0
    return 1
}

sc0710_fw_log() {
    if [[ -n "${SC0710_FW_LOG_FILE:-}" ]]; then
        echo "$*" >> "$SC0710_FW_LOG_FILE"
    fi
    echo "$*"
}

sc0710_is_immutable() {
    [[ -f /run/ostree-booted ]] && return 0
    command -v rpm-ostree &>/dev/null && return 0
    # SteamOS: / is read-only but can be temporarily unlocked, so the write
    # probe below would misreport it as traditional mid-install. Decide by
    # distro identity instead — the layout is immutable either way.
    sc0710_is_steamos_host && return 0
    [[ -L /lib/firmware && "$(readlink -f /lib/firmware)" == /nix/store/* ]] && return 0
    [[ -L /lib/firmware && "$(readlink -f /lib/firmware)" == /gnu/store/* ]] && return 0
    command -v transactional-update &>/dev/null && return 0
    command -v abroot &>/dev/null && return 0
    if [[ -d /lib/firmware ]]; then
        if ! touch /lib/firmware/.sc0710-write-test 2>/dev/null; then
            return 0
        fi
        rm -f /lib/firmware/.sc0710-write-test 2>/dev/null
    fi
    return 1
}

sc0710_init_firmware_paths() {
    sc0710_select_firmware_file
    if sc0710_is_immutable; then
        SC0710_DISTRO_TYPE="immutable"
        SC0710_FIRMWARE_STORE="/var/lib/sc0710/firmware"
        SC0710_FIRMWARE_LINK="/etc/firmware/sc0710"
        SC0710_FIRMWARE_PATH="${SC0710_FIRMWARE_STORE}/${SC0710_FIRMWARE_FILE}"
        SC0710_SRC_DIR="/var/lib/sc0710"
    else
        SC0710_DISTRO_TYPE="traditional"
        SC0710_FIRMWARE_STORE="/lib/firmware/sc0710"
        SC0710_FIRMWARE_PATH="${SC0710_FIRMWARE_STORE}/${SC0710_FIRMWARE_FILE}"
        SC0710_SRC_DIR=""
    fi
}

sc0710_is_4k_pro() {
    lspci -n -v -d 12ab:0710 2>/dev/null | grep -qi "$SC0710_4K_PRO_SUBSYS"
}

sc0710_is_cam_link_pro() {
    lspci -n -v -d 12ab:0710 2>/dev/null | grep -qi "$SC0710_CAM_LINK_PRO_SUBSYS"
}

sc0710_requires_ecp5_firmware() {
    local subsys

    subsys=$(sc0710_pci_subsys 2>/dev/null) || return 1
    case "$subsys" in
        "$SC0710_4K_PRO_SUBSYS"|"$SC0710_CAM_LINK_PRO_SUBSYS") return 0 ;;
        *) return 1 ;;
    esac
}

sc0710_select_firmware_file() {
    local subsys

    [[ -z "$SC0710_FIRMWARE_FILE" ]] || return 0
    subsys=$(sc0710_pci_subsys 2>/dev/null || true)
    case "$subsys" in
        "$SC0710_CAM_LINK_PRO_SUBSYS") SC0710_FIRMWARE_FILE="$SC0710_CAM_LINK_PRO_FIRMWARE_FILE" ;;
        *) SC0710_FIRMWARE_FILE="$SC0710_4K_PRO_FIRMWARE_FILE" ;;
    esac
}

sc0710_pci_subsys() {
    local pcidir subven subdev line

    for pcidir in /sys/bus/pci/drivers/sc0710/0*; do
        if [[ -d "$pcidir" ]]; then
            subven=$(cat "$pcidir/subsystem_vendor" 2>/dev/null | grep -iE '0x[0-9a-f]+' -o | sed 's/0x//')
            subdev=$(cat "$pcidir/subsystem_device" 2>/dev/null | grep -iE '0x[0-9a-f]+' -o | sed 's/0x//')
            if [[ -n "$subven" && -n "$subdev" ]]; then
                printf '%s:%s' "$subven" "$subdev"
                return 0
            fi
        fi
    done

    line=$(lspci -n -v -d 12ab:0710 2>/dev/null | grep -i '^[[:space:]]*Subsystem:' | head -1) || return 1
    subven=$(echo "$line" | grep -oiE '[0-9a-f]{4}' | head -1)
    subdev=$(echo "$line" | grep -oiE '[0-9a-f]{4}' | tail -1)
    [[ -n "$subven" && -n "$subdev" ]] || return 1
    printf '%s:%s' "$subven" "$subdev"
}

sc0710_board_name_from_subsys() {
    case "$1" in
        1cfa:000e) printf '%s' 'Elgato 4K60 Pro MK.2' ;;
        1cfa:0011) printf '%s' 'Elgato Cam Link Pro' ;;
        1cfa:0012) printf '%s' 'Elgato 4K Pro' ;;
        1cfa:0006) printf '%s' 'Elgato HD60 Pro (1cfa:0006)' ;;
        *) printf '%s' 'UNKNOWN/GENERIC' ;;
    esac
}

sc0710_detect_card_name() {
    local subsys

    subsys=$(sc0710_pci_subsys) || return 1
    sc0710_board_name_from_subsys "$subsys"
}

sc0710_firmware_file_valid() {
    local path="$1"
    [[ -f "$path" ]] || return 1
    [[ "$(stat -c %s "$path" 2>/dev/null || echo 0)" -gt 1024 ]] || return 1
    return 0
}

sc0710_firmware_present() {
    sc0710_firmware_file_valid "$SC0710_FIRMWARE_PATH" && return 0
    if [[ "$SC0710_DISTRO_TYPE" == "immutable" ]]; then
        sc0710_firmware_file_valid "/lib/firmware/sc0710/${SC0710_FIRMWARE_FILE}" && return 0
        sc0710_firmware_file_valid "/etc/firmware/sc0710/${SC0710_FIRMWARE_FILE}" && return 0
    fi
    return 1
}

# Always repair atomic/immutable layout: symlink + SELinux label.
sc0710_ensure_firmware_layout() {
    if ! sc0710_firmware_present; then
        sc0710_fw_log "ERROR: Firmware file missing at ${SC0710_FIRMWARE_PATH}"
        return 1
    fi

    if [[ "$SC0710_DISTRO_TYPE" == "immutable" ]]; then
        mkdir -p "$SC0710_FIRMWARE_STORE"
        # /etc lives on the read-only rootfs on SteamOS. The symlink is a
        # convenience only — the driver also searches SC0710_FIRMWARE_STORE
        # (/var/lib/sc0710/firmware) directly — so never fail on it.
        if mkdir -p "$SC0710_FIRMWARE_LINK" 2>/dev/null && \
           ln -sfn "$SC0710_FIRMWARE_PATH" "${SC0710_FIRMWARE_LINK}/${SC0710_FIRMWARE_FILE}" 2>/dev/null; then
            sc0710_fw_log "Firmware symlink: ${SC0710_FIRMWARE_LINK}/${SC0710_FIRMWARE_FILE} -> ${SC0710_FIRMWARE_PATH}"
        else
            sc0710_fw_log "NOTE: could not create ${SC0710_FIRMWARE_LINK} (read-only /etc); the driver reads ${SC0710_FIRMWARE_PATH} directly."
        fi
    fi

    chcon -t firmware_t "$SC0710_FIRMWARE_PATH" 2>/dev/null || true
    if [[ "$SC0710_DISTRO_TYPE" == "immutable" ]]; then
        chcon -h -t firmware_t "${SC0710_FIRMWARE_LINK}/${SC0710_FIRMWARE_FILE}" 2>/dev/null || true
    fi
    return 0
}

# Probe success == the card is bound to the driver: on ECP5-based cards the driver
# fails its probe when the ECP5 can't be programmed, so bind state IS the
# FPGA state — no kernel-log parsing needed.
sc0710_card_bound() {
    local dev
    for dev in "/sys/bus/pci/drivers/${SC0710_DRV_NAME}"/0000:*; do
        [[ -e "$dev" ]] && return 0
    done
    return 1
}

SC0710_LAST_UNLOAD_NODES=()

# Collect video and ALSA device nodes currently owned by $drv. Must be called
# BEFORE PCI unbind because sysfs/proc links disappear on disconnect and open
# file descriptors become "<path> (deleted)".
sc0710_collect_driver_nodes() {
    local drv="${1:-$SC0710_DRV_NAME}"
    local drv_dir="/sys/bus/pci/drivers/${drv}"
    local v bdf carddir cardname card_link n dev

    for v in /sys/class/video4linux/video*; do
        [[ -e "$v" ]] || continue
        if [[ "$(readlink -f "$v/device/driver" 2>/dev/null || true)" == */"$drv" ]]; then
            printf '/dev/%s\n' "$(basename "$v")"
        fi
    done

    for bdf in "$drv_dir"/[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]:*; do
        [[ -d "$bdf" ]] || continue
        for carddir in "$bdf"/sound/card*; do
            [[ -d "$carddir" ]] || continue
            cardname="$(basename "$carddir")"
            n="${cardname#card}"
            [[ "$n" =~ ^[0-9]+$ ]] || continue
            printf '/dev/snd/controlC%s\n' "$n"
            for dev in /dev/snd/pcmC"${n}"D*; do
                [[ -e "$dev" ]] && printf '%s\n' "$dev"
            done
        done
    done

    for carddir in /sys/class/sound/card*; do
        [[ -e "$carddir" ]] || continue
        if [[ "$(readlink -f "$carddir/device/driver" 2>/dev/null || true)" == */"$drv" ]]; then
            cardname="$(basename "$carddir")"
            n="${cardname#card}"
            [[ "$n" =~ ^[0-9]+$ ]] || continue
            printf '/dev/snd/controlC%s\n' "$n"
            for dev in /dev/snd/pcmC"${n}"D*; do
                [[ -e "$dev" ]] && printf '%s\n' "$dev"
            done
        fi
    done

    card_link=$(readlink "/proc/asound/${drv}" 2>/dev/null || true)
    if [[ "$card_link" == card* ]]; then
        n="${card_link#card}"
        if [[ "$n" =~ ^[0-9]+$ ]]; then
            printf '/dev/snd/controlC%s\n' "$n"
            for dev in /dev/snd/pcmC"${n}"D*; do
                [[ -e "$dev" ]] && printf '%s\n' "$dev"
            done
        fi
    fi
}

# Scan /proc/*/fd for processes holding any of the given device paths open
# (matching both live paths and "<path> (deleted)" after disconnect). When no
# paths are given (e.g. device was already unbound), match deleted video/ALSA
# control/pcm nodes so stale holders remain visible.
# Outputs tab-separated lines: PID<tab>COMM<tab>TARGET
sc0710_find_device_holders() {
    local nodes_joined=""
    if [[ $# -gt 0 ]]; then
        printf -v nodes_joined '%s\n' "$@"
    fi

    { find /proc -maxdepth 3 \
        -regextype posix-extended -regex '/proc/[0-9]+/fd/[0-9]+' \
        -type l -printf '%h\t%l\n' 2>/dev/null || true; } | \
    SC0710_HOLDER_NODES="$nodes_joined" awk '
        BEGIN {
            n = split(ENVIRON["SC0710_HOLDER_NODES"], arr, "\n")
            has_nodes = 0
            for (i = 1; i <= n; i++) {
                if (arr[i] != "") {
                    want[arr[i]] = 1
                    has_nodes = 1
                }
            }
        }
        {
            tab = index($0, "\t")
            if (tab == 0) next
            dir = substr($0, 1, tab - 1)
            tgt = substr($0, tab + 1)
            clean = tgt
            sub(/ \(deleted\)$/, "", clean)
            matched = 0
            if (has_nodes) {
                if (clean in want) matched = 1
            } else if (tgt ~ /^\/dev\/(video[0-9]+|snd\/(control|pcm)C[0-9][^ ]*) \(deleted\)$/) {
                matched = 1
            }
            if (!matched) next
            pid = dir
            sub(/^\/proc\//, "", pid)
            sub(/\/fd$/, "", pid)
            key = pid "\t" tgt
            if (key in seen) next
            seen[key] = 1
            comm = "unknown"
            cf = "/proc/" pid "/comm"
            if ((getline line < cf) > 0)
                comm = line
            close(cf)
            print pid "\t" comm "\t" tgt
        }
    ' | sort -t$'\t' -k1,1n -k3,3
}

# Print human-readable holder listing for the given device paths.
# Returns 0 if at least one holding process was found, 1 otherwise.
sc0710_print_device_holders() {
    local found=0 pid comm tgt cur_pid="" cur_comm="" cur_tgts=""

    while IFS=$'\t' read -r pid comm tgt; do
        [[ -n "$pid" ]] || continue
        found=1
        if [[ "$pid" == "$cur_pid" ]]; then
            cur_tgts+=", ${tgt}"
        else
            if [[ -n "$cur_pid" ]]; then
                sc0710_fw_log "  PID ${cur_pid} (${cur_comm}): ${cur_tgts}"
            fi
            cur_pid="$pid"
            cur_comm="$comm"
            cur_tgts="$tgt"
        fi
    done < <(sc0710_find_device_holders "$@")

    if [[ -n "$cur_pid" ]]; then
        sc0710_fw_log "  PID ${cur_pid} (${cur_comm}): ${cur_tgts}"
    fi
    [[ "$found" -eq 1 ]]
}

# Deprecated: stopping PipeWire sockets can break complex audio routing setups.
# Kept only as a safe non-destructive stub in case an older script calls it.
sc0710_stop_media_consumers() {
    sc0710_fw_log "NOTE: sc0710_stop_media_consumers is deprecated; use sc0710_unload_driver_clean instead (no PipeWire disruption)."
    return 1
}

# Read /proc/modules directly: under pipefail (installer, build-and-load.sh)
# "lsmod | grep -q" fails on a match, because grep exits first and lsmod dies
# of SIGPIPE, so a loaded driver would look unloaded.
sc0710_driver_loaded() {
    grep -q "^${SC0710_DRV_NAME:-sc0710} " /proc/modules
}

# Give devices back to the driver after an unload that did not go through, so
# a refused unload leaves a working card instead of a loaded, unbound driver.
sc0710_rebind_devices() {
    local drv="${SC0710_DRV_NAME:-sc0710}" bdf
    for bdf in "$@"; do
        sc0710_fw_log "Rebinding ${drv} to PCI device ${bdf} (its /dev/videoN number may change)..."
        printf '%s\n' "$bdf" 2>/dev/null > "/sys/bus/pci/drivers/${drv}/bind" || \
            sc0710_fw_log "WARNING: Could not rebind ${bdf}; close the apps above and run: sc0710-cli --restart"
    done
}

# Zero-disruption driver unload:
#   1. Snapshot bound video/ALSA nodes so holder diagnostics catch "(deleted)" fds.
#   2. Unbind every PCI device bound to /sys/bus/pci/drivers/${drv}.
#   3. Poll /sys/module/${drv}/refcnt every 50ms (up to 3s) until it reaches 0.
#   4. Run rmmod ${drv}; on timeout/failure print exact /proc/*/fd holders, rebind
#      the devices and return 1.
# Leaves PipeWire, WirePlumber, active audio routing, and other cards untouched.
sc0710_unload_driver_clean() {
    local drv="${SC0710_DRV_NAME:-sc0710}"
    local drv_dir="/sys/bus/pci/drivers/${drv}"
    local unbind_file="${drv_dir}/unbind"
    local refcnt_file="/sys/module/${drv}/refcnt"
    local -a bdfs=() nodes=()
    local bdf refcnt="" i unbind_err=0

    SC0710_LAST_UNLOAD_NODES=()
    sc0710_driver_loaded || return 0

    mapfile -t nodes < <(sc0710_collect_driver_nodes "$drv" | sort -u)
    SC0710_LAST_UNLOAD_NODES=("${nodes[@]}")

    if [[ -d "$drv_dir" ]]; then
        if [[ -w "$unbind_file" ]]; then
            for bdf in "$drv_dir"/[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F]:*; do
                [[ -e "$bdf" ]] || continue
                bdfs+=("$(basename "$bdf")")
            done
            for bdf in "${bdfs[@]}"; do
                sc0710_fw_log "Unbinding ${drv} PCI device ${bdf}..."
                if ! printf '%s\n' "$bdf" > "$unbind_file" 2>/dev/null; then
                    sc0710_fw_log "WARNING: Failed to unbind ${bdf} from ${drv}"
                    unbind_err=1
                fi
            done
        else
            sc0710_fw_log "WARNING: ${unbind_file} is not writable (root required?)"
        fi
    fi

    for ((i = 0; i <= 60; i++)); do
        sc0710_driver_loaded || return 0
        if [[ -r "$refcnt_file" ]]; then
            refcnt=$(tr -d '[:space:]' < "$refcnt_file" 2>/dev/null || echo "")
            [[ "$refcnt" == "0" ]] && break
        fi
        (( i < 60 )) && sleep 0.05
    done

    if [[ -r "$refcnt_file" ]]; then
        refcnt=$(tr -d '[:space:]' < "$refcnt_file" 2>/dev/null || echo "")
    else
        refcnt=""
    fi

    if [[ -z "$refcnt" || "$refcnt" == "0" ]]; then
        if rmmod "$drv" 2>/dev/null; then
            return 0
        fi
        sleep 0.05
        if rmmod "$drv" 2>/dev/null; then
            return 0
        fi
    fi

    sc0710_driver_loaded || return 0

    sc0710_fw_log "ERROR: ${drv} could not be unloaded cleanly (refcnt=${refcnt:-unknown}, unbind_err=${unbind_err})."
    sc0710_fw_log "Processes still holding ${drv} device node(s):"
    if ! sc0710_print_device_holders "${nodes[@]}"; then
        sc0710_fw_log "  (no open /dev/video* or /dev/snd/* fd matched; check lsmod / kernel refs)"
    fi
    sc0710_rebind_devices "${bdfs[@]}"
    return 1
}

sc0710_unload_driver() {
    sc0710_unload_driver_clean
}

# Remove stale /lib/modules/*/extra/sc0710 trees left by DKMS, kmod, or old installs.
# Atomic loads via insmod from /var/lib/sc0710/build/ only — a leftover extra/
# registration makes insmod fail with "File exists" or loads the wrong .ko.
# On ostree/Bazzite, extra/ often lives on a read-only deployment; blacklist +
# rmmod is enough — deleting the file is optional.
sc0710_ensure_modprobe_blacklist() {
    local conf="/etc/modprobe.d/${SC0710_DRV_NAME}-atomic.conf"

    [[ "${SC0710_DISTRO_TYPE:-}" == "immutable" ]] || return 0
    [[ -f "$conf" ]] && grep -q "^blacklist ${SC0710_DRV_NAME}\$" "$conf" 2>/dev/null && return 0

    if ! cat 2>/dev/null > "$conf" <<EOF
# SC0710 on atomic distros: do not auto-load stale copies under /lib/modules/*/extra/.
# sc0710-build.service loads ${SC0710_SRC_DIR:-/var/lib/sc0710}/build/${SC0710_DRV_NAME}.ko via insmod.
blacklist ${SC0710_DRV_NAME}
EOF
    then
        # SteamOS keeps /etc on the read-only rootfs. Not fatal: nothing can
        # auto-load a stale module from there either.
        sc0710_fw_log "NOTE: could not write ${conf} (read-only /etc); skipping the blacklist."
        return 0
    fi
    sc0710_fw_log "Installed modprobe blacklist at ${conf}"
}

sc0710_clear_stale_kernel_registration() {
    local kernel_ver extra_dir owner ko_path

    kernel_ver="$(uname -r)"
    extra_dir="/lib/modules/${kernel_ver}/extra/${SC0710_DRV_NAME}"

    sc0710_ensure_modprobe_blacklist
    sc0710_unload_driver || true

    [[ -d "$extra_dir" ]] || return 0

    sc0710_fw_log "Removing stale kernel module tree: ${extra_dir}"
    if rm -rf "$extra_dir" 2>/dev/null; then
        depmod -a "$kernel_ver" 2>/dev/null || depmod -a 2>/dev/null || true
        return 0
    fi

    sc0710_fw_log "WARNING: Could not remove ${extra_dir} (read-only filesystem — common on ostree/Bazzite)"
    sc0710_fw_log "WARNING: The stale .ko can stay on disk; blacklist + unload lets our insmod path work."

    for ko_path in "${extra_dir}/${SC0710_DRV_NAME}.ko.xz" "${extra_dir}/${SC0710_DRV_NAME}.ko"; do
        if [[ -f "$ko_path" ]] && command -v rpm &>/dev/null; then
            owner=$(rpm -qf "$ko_path" 2>/dev/null || true)
            if [[ -n "$owner" ]]; then
                sc0710_fw_log "NOTE: Stale module is owned by RPM: ${owner}"
                sc0710_fw_log "NOTE: To remove permanently: rpm-ostree uninstall <package-name> (then reboot)"
                break
            fi
        fi
    done
}

sc0710_load_driver() {
    local dep mod err

    sc0710_clear_stale_kernel_registration

    for dep in videodev videobuf2-common videobuf2-v4l2 videobuf2-vmalloc videobuf2-dma-sg snd-pcm; do
        modprobe "$dep" 2>/dev/null || true
    done

    if [[ "$SC0710_DISTRO_TYPE" == "immutable" ]]; then
        mod="${SC0710_SRC_DIR}/build/${SC0710_DRV_NAME}.ko"
        if [[ ! -f "$mod" ]]; then
            sc0710_fw_log "ERROR: Module not found at $mod"
            return 1
        fi
        chcon -t modules_object_t "$mod" 2>/dev/null || true
        if sc0710_driver_loaded; then
            sc0710_fw_log "Driver already loaded."
            return 0
        fi
        err=$(insmod "$mod" 2>&1) || {
            if [[ "$err" == *"File exists"* ]]; then
                sc0710_fw_log "Module slot occupied; unloading and retrying insmod..."
                rmmod "$SC0710_DRV_NAME" 2>/dev/null || true
                sleep 0.5
                if sc0710_driver_loaded; then
                    sc0710_fw_log "Driver still loaded after rmmod attempt."
                elif err=$(insmod "$mod" 2>&1); then
                    return 0
                fi
            fi
            sc0710_fw_log "ERROR: insmod $mod failed: $err"
            dmesg 2>/dev/null | grep -iE "sc0710|insmod|module" | tail -8 >> "${SC0710_FW_LOG_FILE:-/dev/null}" || true
            return 1
        }
        return 0
    fi

    if sc0710_driver_loaded; then
        return 0
    fi
    err=$(modprobe "$SC0710_DRV_NAME" 2>&1) || {
        sc0710_fw_log "ERROR: modprobe ${SC0710_DRV_NAME} failed: $err"
        return 1
    }
    return 0
}

# Load (or reload) the driver and verify the card bound (= ECP5 programmed).
sc0710_ensure_ecp5_programmed() {
    local max_attempts="${1:-2}"
    local attempt

    if ! sc0710_requires_ecp5_firmware; then
        return 0
    fi

    sc0710_ensure_firmware_layout || return 1

    if sc0710_card_bound; then
        sc0710_fw_log "sc0710 is bound to the card — ECP5 FPGA programmed."
        return 0
    fi

    # Probe runs synchronously during load, so each attempt is settled when
    # sc0710_load_driver returns; a failed probe leaves the card unbound.
    # It also leaves the module loaded, and sc0710_load_driver returns success
    # for a loaded module, so unload first or retries never re-run the probe.
    for ((attempt = 1; attempt <= max_attempts; attempt++)); do
        sc0710_fw_log "Card not bound; (re)loading driver (attempt ${attempt}/${max_attempts})..."
        if sc0710_driver_loaded; then
            sc0710_unload_driver || true
        fi
        if ! sc0710_load_driver; then
            sc0710_fw_log "WARNING: Driver load failed on attempt ${attempt}"
            sleep 2
            continue
        fi
        if sc0710_card_bound; then
            sc0710_fw_log "sc0710 is bound to the card — ECP5 FPGA programmed."
            return 0
        fi
        sleep 2
    done

    sc0710_fw_log "ERROR: sc0710 did not bind after ${max_attempts} attempts — probe failed (see dmesg for the reason)."
    return 1
}
