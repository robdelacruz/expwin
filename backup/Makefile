# Usage:
# make DEV=MINGW|MSVC

# MINGW
CC=gcc
CCOUT=-o 
CFLAGS=-mwindows -mconsole
CFLAGS+= -DUNICODE -D_UNICODE -D_DEBUG -D_WINDOWS 
LIBS=-lws2_32

# MSVC
ifeq ($(DEV),MSVC)
CC=cl
CCOUT=-Fe:
CFLAGS=
CFLAGS+= -DUNICODE -D_UNICODE -D_DEBUG -D_WINDOWS 
LIBS=-link user32.lib gdi32.lib ws2_32.lib -subsystem:windows
endif

all: t.exe

t.exe: t.c clib.c cnet.c
	$(CC) $(CCOUT)$@ $^ $(CFLAGS) $(LIBS)

clean:
	rm t.exe

