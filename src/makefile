
# Compiler and flags
CC = gcc
CFLAGS = -O3 -march=native -mtune=native -flto -ffast-math -fno-math-errno -fno-trapping-math -Wall -Wextra -std=c99 -g -I/usr/include/cairo -I/usr/include/libxml2 $(shell pkg-config --cflags glib-2.0)
LDFLAGS = -lm -flto

CXX = g++
CXXFLAGS = -O3 -march=native -mtune=native -flto -ffast-math -fno-math-errno -fno-trapping-math -Wall -Wextra -std=c++17 -g
CLIPPER2_DIR = ../deps/Clipper2/CPP/Clipper2Lib
CLIPPER2_INC = -I$(CLIPPER2_DIR)/include
CLIPPER2_OBJS = $(OBJDIR)/clipper2_clipper.engine.o $(OBJDIR)/clipper2_clipper.offset.o
CLIPPER2_WRAP_OBJS = $(OBJDIR)/clipper2_wrap.o $(CLIPPER2_OBJS)

# Directories
OBJDIR = .build
BINDIR = bin

# Installation directory
PREFIX = /usr/local
BINPREFIX = $(PREFIX)/bin
MANDIR = $(PREFIX)/share/man
MAN1DIR = $(MANDIR)/man1
LA_CONFIGDIR ?= /etc/la-tools

# Helper function to add object directory prefix
obj = $(addprefix $(OBJDIR)/, $(1:=.o))

# Executables (files starting with la_)
EXECS = la_bounds la_dedup la_dup la_g2pdf la_g2svg la_opt la_panel la_pos la_rot la_strip la_svg2g la_wrap
EXEC_TARGETS = $(addprefix $(BINDIR)/, $(EXECS))

# Phony targets
.PHONY: all clean install uninstall install-man uninstall-man install-settings test

# Default target
all: $(EXEC_TARGETS)

# Create directories
$(shell mkdir -p $(OBJDIR) $(BINDIR))

# Compile object files
$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@) 
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CLIPPER2_INC) -c $< -o $@

$(OBJDIR)/clipper2_%.o: $(CLIPPER2_DIR)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CLIPPER2_INC) -c $< -o $@

clipper2-wrap: $(CLIPPER2_WRAP_OBJS)

$(OBJDIR)/png_parser.o: png_parser.c
	@mkdir -p $(dir $@) 
	$(CC) $(CFLAGS) -c $< -lpng -o $@

$(OBJDIR)/la_g2pdf.o: la_g2vec.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DBUILD_PDF -c $< -o $@

$(OBJDIR)/la_g2svg.o: la_g2vec.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Link executables
$(BINDIR)/la_bounds: $(call obj, la_bounds gcode line)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_dedup: $(call obj, la_dedup gcode line overlap)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_dup: $(call obj, la_dup gcode line util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_g2pdf: $(call obj, la_g2pdf gcode line plot util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -lcairo -o $@

$(BINDIR)/la_g2svg: $(call obj, la_g2svg gcode line plot util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -lcairo -o $@

$(BINDIR)/la_opt: $(call obj, la_opt gcode line grbl util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -pthread -o $@

$(BINDIR)/la_panel: $(call obj, la_panel gcode line)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_pos: $(call obj, la_pos gcode line util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_rot: $(call obj, la_rot gcode line util)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_strip: $(call obj, la_strip gcode line)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_wrap: $(call obj, la_wrap gcode line)
	$(CC) $(CFLAGS) $^ $(LDFLAGS) -o $@

$(BINDIR)/la_svg2g: $(call obj, la_svg2g gcode line grbl svg_transform svg_path util png_parser raster inset) $(CLIPPER2_WRAP_OBJS)
	$(CXX) $(CXXFLAGS) $^ $(LDFLAGS) -lxml2 -lglib-2.0 -lpng -o $@

# Tests
test: $(EXEC_TARGETS)
	@sh ../test/run.sh

# Installation
install: $(EXEC_TARGETS) install-man install-settings
	@mkdir -p $(BINPREFIX)
	@for exec in $(EXEC_TARGETS); do \
		install -m 755 $$exec $(BINPREFIX)/$$(basename $$exec); \
		echo "Installed $$(basename $$exec)"; \
	done

install-man:
	@mkdir -p $(MAN1DIR)
	@for page in ../man/man1/*.1; do \
		[ -f "$$page" ] || continue; \
		install -m 644 "$$page" $(MAN1DIR)/$$(basename $$page); \
		echo "Installed man page $$(basename $$page)"; \
	done

install-settings:
	@mkdir -p $(LA_CONFIGDIR)
	@for conf in ../settings/la_wrap_template; do \
		[ -f "$$conf" ] || continue; \
		name=$$(basename $$conf); \
		if [ -e "$(LA_CONFIGDIR)/$$name" ]; then \
			echo "Keeping existing $(LA_CONFIGDIR)/$$name"; \
		else \
			install -m 644 "$$conf" $(LA_CONFIGDIR)/$$name; \
			echo "Installed settings $$name"; \
		fi; \
	done

# Uninstallation
uninstall: uninstall-man
	@for exec in $(EXECS); do \
		rm -f $(BINPREFIX)/$$exec; \
		echo "Removed $$exec"; \
	done

uninstall-man:
	@for page in ../man/man1/*.1; do \
		[ -f "$$page" ] || continue; \
		rm -f $(MAN1DIR)/$$(basename $$page); \
		echo "Removed man page $$(basename $$page)"; \
	done

# Clean build artifacts
clean:
	rm -rf $(OBJDIR) $(BINDIR)
	@echo "Clean complete"

