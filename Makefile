# Build the USB soundcard record/wait/playback loop app.
#
#   make            # build ./loop_app
#   make run        # build and run (auto-detects latest USB card)
#   make clean      # remove the binary
#
# Requires: sudo apt-get install -y libasound2-dev build-essential

CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra
LDLIBS  := -lasound
TARGET  := loop_app

$(TARGET): loop_app.c
	$(CC) $(CFLAGS) $< -o $@ $(LDLIBS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: run clean
