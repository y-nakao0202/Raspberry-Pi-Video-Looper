#!/bin/sh

CUSTOM_BOARD_DIR="$(dirname $0)"
GENIMAGE_CFG=""
START_FILE=""
FIXUP_FILE=""
GENIMAGE_TMP="${BUILD_DIR}/genimage.tmp"

# Pass an empty rootpath. genimage makes a full copy of the given rootpath to
# ${GENIMAGE_TMP}/root so passing TARGET_DIR would be a waste of time and disk
# space. We don't rely on genimage to build the rootfs image, just to insert a
# pre-built one in the disk image.

trap 'rm -rf "${ROOTPATH_TMP}"' EXIT
ROOTPATH_TMP="$(mktemp -d)"

echo "Post-image: processing $@"

# Process custom args
for arg in "$@"
do
	case "${arg}" in
		--genimage0)
			echo "Genimage set to genimage0.cfg"
			GENIMAGE_CFG="${CUSTOM_BOARD_DIR}/genimage0.cfg"
			START_FILE="start.elf"
			FIXUP_FILE="fixup.dat"
		;;
		--genimage4)
			echo "Genimage set to genimage4.cfg"
			GENIMAGE_CFG="${CUSTOM_BOARD_DIR}/genimage4.cfg"
			START_FILE="start4.elf"
			FIXUP_FILE="fixup4.dat"
		;;
	esac
done


# Override cmdline.txt
cat << __EOF__ > "${BINARIES_DIR}/rpi-firmware/cmdline.txt"
console=ttyAMA0,115200 ipv6.disable=1 consoleblank=0 vt.global_cursor_default=0 fbcon=logo-pos:center cpufreq.default_governor=ondemand quiet root=/dev/mmcblk0p2 ro rootwait
__EOF__

# Override config.txt
cat << __EOF__ > "${BINARIES_DIR}/rpi-firmware/config.txt"
start_file=${START_FILE}
fixup_file=${FIXUP_FILE}
kernel=zImage
gpu_mem_256=128
gpu_mem_512=196
gpu_mem_1024=384
boot_delay=0
initial_turbo=60
disable_splash=1
enable_uart=1
dtoverlay=disable-bt
dtoverlay=disable-wifi
dtoverlay=dwc2,dr_mode=peripheral
device_tree=bcm2708-rpi-zero-w.dtb

# The LEDs' detect lines (lss-player): GPIO23 for HALO (the ring), GPIO19
# for ABYSS (the tape), inputs with a pull-up. An LED's plug ties its
# line to GND: low, plugged in; high, not.
gpio=19,23=ip,pu

hdmi_force_hotplug=1
hdmi_group=2
hdmi_mode=87
hdmi_timings=440 1 30 20 30 1920 1 10 5 10 0 0 0 60 0 60680000 1
disable_overscan=1
__EOF__

# The video partition, LSS_VIDEO, as the PC sees it:
#   LSS-Settings.exe   the settings screen, on Windows (tools/lss-settings)
#   Readme.txt         the user guide
#   Config/Config.txt  the playback settings (lss-player reads it)
#   Config/settings.html  the settings screen, in a browser; the app shows it
#   Videos/            the videos
# Made here, as genimage puts files only at the top of a FAT image; the
# SD image (genimage0.cfg) takes it as it is.
VIDEO_IMG="${BINARIES_DIR}/lss-video.vfat"
rm -f "${VIDEO_IMG}"
truncate -s 3G "${VIDEO_IMG}"
mkfs.vfat -F 32 -n LSS_VIDEO "${VIDEO_IMG}" >/dev/null
export MTOOLS_SKIP_CHECK=1
mmd -i "${VIDEO_IMG}" ::Config ::Videos
mcopy -i "${VIDEO_IMG}" "${CUSTOM_BOARD_DIR}/Readme.txt" ::Readme.txt
mcopy -i "${VIDEO_IMG}" "${CUSTOM_BOARD_DIR}/video-config.txt" ::Config/Config.txt
mcopy -i "${VIDEO_IMG}" "${CUSTOM_BOARD_DIR}/settings.html" ::Config/settings.html

# The Windows app, if it was built (the build workflow builds it)
if [ -f "${CUSTOM_BOARD_DIR}/LSS-Settings.exe" ]; then
	mcopy -i "${VIDEO_IMG}" "${CUSTOM_BOARD_DIR}/LSS-Settings.exe" ::LSS-Settings.exe
else
	echo "LSS-Settings.exe not built: not in the video partition"
fi
mdir -/ -i "${VIDEO_IMG}" ::

echo "Generating SD image"
rm -rf "${GENIMAGE_TMP}"

genimage                           \
	--rootpath "${ROOTPATH_TMP}"     \
	--tmppath "${GENIMAGE_TMP}"    \
	--inputpath "${BINARIES_DIR}"  \
	--outputpath "${BINARIES_DIR}" \
  --config "${GENIMAGE_CFG}"

exit $?

