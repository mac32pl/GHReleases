# Budowanie: make            (Linux/WSL/MSYS2 z i686-w64-mingw32-gcc)
#            make test       (narzedzie konsolowe do testow sieci)
CROSS  ?= i686-w64-mingw32-
CC      = $(CROSS)gcc
WINDRES = $(CROSS)windres
OBJDUMP = $(CROSS)objdump
B      ?= build
BR      = third_party/bearssl-0.6

# Zadnych SSE/CPUID/RDRAND: kod ma dzialac od 486 w gore.
CFLAGS  = -Os -march=i486 -mtune=pentium -fno-strict-aliasing -fno-ident -fno-builtin \
  -fno-tree-loop-distribute-patterns -fno-stack-protector -fno-asynchronous-unwind-tables \
  -ffunction-sections -fdata-sections -fcf-protection=none -Wall \
  -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400 -D_WIN32_IE=0x0300 \
  -DWIN32_LEAN_AND_MEAN -I$(BR)/inc -Isrc
BRFLAGS = -O2 -I$(BR)/src -DBR_LOMUL=0 -DBR_RDRAND=0 -DBR_SSE2=0 -DBR_AES_X86NI=0 \
  -DBR_USE_URANDOM=0 -DBR_USE_WIN32_RAND=0 -DBR_USE_UNIX_TIME=0 -DBR_USE_WIN32_TIME=0
LDFLAGS = -s -Wl,--gc-sections -Wl,--major-os-version=4 -Wl,--minor-os-version=0 \
  -Wl,--major-subsystem-version=4 -Wl,--minor-subsystem-version=0 \
  -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--no-insert-timestamp
LIBS    = -lwsock32 -lcomctl32 -lcomdlg32 -lgdi32 -luser32 -lkernel32

BRSRC  := $(shell find $(BR)/src -name '*.c')
BROBJ  := $(patsubst $(BR)/src/%.c,$(B)/br/%.o,$(BRSRC))
COMMON  = $(B)/util.o $(B)/https.o $(B)/github.o

all: GHReleases.exe
test: $(B)/cli.exe

GHReleases.exe: $(B)/crt0.o $(B)/main.o $(COMMON) $(B)/app.res $(B)/libbr.a
	$(CC) -nostdlib -mwindows -Wl,-e,_start@0 $(LDFLAGS) -o $@ $^ $(LIBS) -lgcc

$(B)/cli.exe: $(B)/crt0.o $(B)/cli.o $(COMMON) $(B)/libbr.a
	$(CC) -nostdlib -mconsole -Wl,-e,_start@0 $(LDFLAGS) -o $@ $^ $(LIBS) -lgcc

$(B)/libbr.a: $(BROBJ)
	@rm -f $@ && $(CROSS)ar rcs $@ $^
$(B)/br/%.o: $(BR)/src/%.c
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) $(BRFLAGS) -w -c -o $@ $<
$(B)/cli.o: tests/cli.c src/*.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/%.o: src/%.c src/*.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<
$(B)/app.res: res/app.rc res/app.ico res/app.manifest
	@mkdir -p $(@D)
	$(WINDRES) -O coff -Ires -o $@ $<
clean:
	rm -rf $(B) GHReleases.exe
.PHONY: all test clean
