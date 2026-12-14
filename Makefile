# GO Enhance Your Bluetooth! (PSPDEV toolchain). PSP Go VSH/GAME/POPS, PRO-B10.
TARGET = gobt
OBJS = src/plugin.o src/gbk_core.o src/gbr_core.o src/pro_imports.o src/fingerprint.o

BUILD_PRX = 1
PRX_EXPORTS = exports.exp
USE_KERNEL_LIBS = 1
USE_KERNEL_LIBC = 1
PSP_FW_VERSION = 660

INCDIR = include src
CFLAGS = -Os -G0 -Wall -Wextra -Werror -Wshadow -Wformat=2 -fno-builtin-printf \
         -fno-strict-aliasing -D_PSP_FW_VERSION=660
ASFLAGS = $(CFLAGS)
LIBS = -lgcc

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

# Header/signature changes must rebuild the PSP objects too.
src/gbk_core.o: include/gbk_core.h include/fingerprint.h
src/plugin.o: include/gbk_core.h include/gbr_core.h include/fingerprint.h src/restart_runtime.inc src/speaker.inc
src/gbr_core.o: include/gbr_core.h include/gbk_core.h include/fingerprint.h

src/fingerprint.o: include/fingerprint.h src/fingerprints.inc
