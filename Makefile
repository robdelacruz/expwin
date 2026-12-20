CFLAGS=-mwindows -mconsole
CFLAGS+= -DUNICODE -D_UNICODE -D_DEBUG -D_WINDOWS 
CFLAGS+= -Wno-deprecated-declarations -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable
#CFLAGS+= -W --verbose
LIBS=-lws2_32 -lgdi32 -lcomctl32

all: t.exe

t.res: t.rc
	windres -o $@ -O coff $^

t.exe: t.c t.res clib.c
	gcc -o $@ $^ $(CFLAGS) $(LIBS)

t2.exe: t2.c clib.c
	gcc -o $@ $^ $(CFLAGS) $(LIBS)

clean:
	rm t.exe t.res t2.exe

