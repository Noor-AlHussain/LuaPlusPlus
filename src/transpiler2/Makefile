# src/transpiler2/Makefile
# Lua++ Professional Transpiler v2
# Copyright (c) 2025-2026 Noor AlHussain — MIT License

CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -Wno-unused-parameter \
          -Wno-stringop-truncation \
          -Wno-address \
          -Wno-unused-function \
          -I.. -I../../luajit/src
AR      = ar
ARFLAGS = rcs

# All source files
SRCS = \
    core/transpiler_core.c  \
    core/emit.c             \
    core/scope.c            \
    core/symbol_table.c     \
    emitters/emit_expr.c    \
    emitters/emit_stmt.c    \
    emitters/emit_class.c   \
    emitters/emit_func.c    \
    emitters/emit_module.c  \
    optimizer/optimizer.c   \
    codegen/codegen.c       \
    codegen/sourcemap.c

OBJS = $(SRCS:.c=.o)

# Static library
TARGET = libtranspiler2.a

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(AR) $(ARFLAGS) $@ $^
	@echo "Built $(TARGET) ($(words $(OBJS)) objects)"

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

# Dependencies (simplified)
core/transpiler_core.o: core/transpiler_core.c core/transpiler_core.h \
    core/emit.h core/scope.h core/symbol_table.h codegen/sourcemap.h
core/emit.o:         core/emit.c         core/emit.h
core/scope.o:        core/scope.c        core/scope.h
core/symbol_table.o: core/symbol_table.c core/symbol_table.h core/scope.h
emitters/emit_expr.o: emitters/emit_expr.c emitters/emit_expr.h \
    core/transpiler_core.h
emitters/emit_stmt.o: emitters/emit_stmt.c emitters/emit_stmt.h \
    emitters/emit_expr.h
emitters/emit_class.o: emitters/emit_class.c emitters/emit_class.h
emitters/emit_func.o:  emitters/emit_func.c  emitters/emit_stmt.h
emitters/emit_module.o: emitters/emit_module.c emitters/emit_stmt.h
optimizer/optimizer.o:  optimizer/optimizer.c  optimizer/optimizer.h
codegen/codegen.o:      codegen/codegen.c      codegen/codegen.h
codegen/sourcemap.o:    codegen/sourcemap.c    codegen/sourcemap.h
