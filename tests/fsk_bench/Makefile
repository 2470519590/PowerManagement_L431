# Invoke from L431PM: make -f tests/fsk_bench/Makefile ... all
override BUILD_DIR := build/fsk_bench
override TARGET := L431_FSK_BENCH
include Makefile
# Reuse the production oscillator setup, but never execute the production main.
C_SOURCES += tests/fsk_bench/bench_main.c
C_INCLUDES += -Itests/fsk_bench
vpath %.c tests/fsk_bench
$(BUILD_DIR)/main.o: CFLAGS += -Dmain=L431_ProductionMain_NotCalled
$(BUILD_DIR)/bench_main.o: tests/fsk_bench/bench_main.c tests/fsk_bench/bench_payload.h | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) $< -o $@
$(BUILD_DIR)/$(TARGET).elf: $(BUILD_DIR)/bench_main.o
