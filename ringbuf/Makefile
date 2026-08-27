CC ?= gcc
CLANG ?= clang
CFLAGS ?= -O2 -Wall
BPF_CFLAGS ?= -O2 -g -target bpf -D__TARGET_ARCH_x86 -I/usr/include/x86_64-linux-gnu -Wall

all: ringbuf_target ringbuf_bench.bpf.o ringbuf_loader

ringbuf_target: ringbuf_target.c
	$(CC) $(CFLAGS) $< -o $@

ringbuf_bench.bpf.o: ringbuf_bench.bpf.c
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

ringbuf_loader: ringbuf_loader.c
	$(CC) $(CFLAGS) $< -o $@ -lbpf -lelf -lz -lpthread

clean:
	rm -f ringbuf_target ringbuf_bench.bpf.o ringbuf_loader

.PHONY: all clean
