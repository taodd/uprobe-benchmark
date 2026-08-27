CC ?= gcc
CLANG ?= clang
CFLAGS ?= -O2 -Wall
BPF_CFLAGS ?= -O2 -target bpf -I/usr/include/x86_64-linux-gnu -Wall

all: uprobe_target uprobe_bpf.bpf.o uprobe_loader

uprobe_target: uprobe_target.c
	$(CC) $(CFLAGS) $< -o $@ -lpthread

uprobe_bpf.bpf.o: uprobe_bpf.bpf.c
	$(CLANG) $(BPF_CFLAGS) -c $< -o $@

uprobe_loader: uprobe_loader.c
	$(CC) $(CFLAGS) $< -o $@ -lbpf -lelf -lz

clean:
	rm -f uprobe_target uprobe_bpf.bpf.o uprobe_loader results_*.json results_*.log

.PHONY: all clean
