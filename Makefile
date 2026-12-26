CFLAGS=-mwindows -mconsole
CFLAGS+= -DUNICODE -D_UNICODE -D_DEBUG -D_WINDOWS 
CFLAGS+= -Wno-deprecated-declarations -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable
#CFLAGS+= -W --verbose
LIBS=-lws2_32 -lgdi32 -lcomctl32

all: wexp.exe

wexp.res: wexp.rc
	windres -o $@ -O coff $^

wexp.exe: wexp.c wexp.res clib.c
	gcc -o $@ $^ $(CFLAGS) $(LIBS)

t2.exe: t2.c clib.c
	gcc -o $@ $^ $(CFLAGS) $(LIBS)

clean:
	rm wexp.exe wexp.res t2.exe *.o

