# Makefile for kaze — tiny native macOS fan curve daemon & menu bar app.

CC      := clang
CFLAGS  := -std=c11 -O2 -Wall -Wextra -Wshadow -Wpedantic -Werror -mmacosx-version-min=13.0
OBJCFL  := -O2 -fobjc-arc -Wall -Wextra -Wshadow -Werror -mmacosx-version-min=13.0
LDFLAGS := -lm

BUILD   := build
APP     := $(BUILD)/Kaze.app

CORE_C  := src/kaze_curve.c src/kaze_smc.c

.PHONY: all app test clean size

all: $(BUILD)/kazed app

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/kazed: src/kazed.c $(CORE_C) src/kaze_common.h src/kaze_curve.h src/kaze_smc.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ src/kazed.c $(CORE_C) -framework IOKit -framework CoreFoundation $(LDFLAGS)
	@strip -x $@

$(BUILD)/kaze_ui: src/kaze_ui.m $(CORE_C) src/kaze_common.h src/kaze_curve.h src/kaze_smc.h | $(BUILD)
	$(CC) $(OBJCFL) -c -o $(BUILD)/kaze_ui.o src/kaze_ui.m
	$(CC) $(CFLAGS) -c -o $(BUILD)/kaze_curve.o src/kaze_curve.c
	$(CC) $(CFLAGS) -c -o $(BUILD)/kaze_smc.o src/kaze_smc.c
	$(CC) -mmacosx-version-min=13.0 -fobjc-arc -o $@ \
		$(BUILD)/kaze_ui.o $(BUILD)/kaze_curve.o $(BUILD)/kaze_smc.o \
		-framework Cocoa -framework IOKit -framework CoreFoundation $(LDFLAGS)
	@strip -x $@

app: $(BUILD)/kaze_ui launch/Info.plist
	@mkdir -p $(APP)/Contents/MacOS
	@cp $(BUILD)/kaze_ui $(APP)/Contents/MacOS/kaze
	@cp launch/Info.plist $(APP)/Contents/Info.plist
	@codesign --force --sign - $(APP) >/dev/null 2>&1 || true

$(BUILD)/test_curve: tests/test_curve.c src/kaze_curve.c src/kaze_common.h src/kaze_curve.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/test_curve.c src/kaze_curve.c $(LDFLAGS)

test: $(BUILD)/test_curve $(BUILD)/kazed
	@$(BUILD)/test_curve
	@$(BUILD)/kazed --once

size: all
	@ls -lh $(BUILD)/kazed $(APP)/Contents/MacOS/kaze
	@du -sh $(APP)

clean:
	@rm -rf $(BUILD)
