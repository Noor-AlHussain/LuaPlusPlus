#ifndef LUAPP_DEPWALK_H
#define LUAPP_DEPWALK_H

#include "parser/parser.h"

/* Recursively resolves every import/require reachable from the entry
** file (starting from its own already-parsed AST, entry_ast), and
** transpiles each project module exactly once (module_mode=true) into
** <entry-dir>/.luapp-build/<relpath>.lua, mirroring the module's path
** so an unmodified `package.path .. ";DIR/?.lua"` entry finds it via
** plain require() -- no custom searcher needed.
**
** MODULE NAMES follow Lua's own require() convention: '.' and '/' both
** separate path segments, so "sub.mod" and "sub/mod" name the same
** module, sub/mod.lpp. Every segment must be non-empty (which rejects
** "..", absolute paths and "a//b"), so a name can never reach outside
** the project root or the build directory. An invalid name is a build
** failure ("Module Error: ... invalid module name").
**
** Every import string resolves relative to the ENTRY FILE's own
** directory (a single project root), not to whichever file does the
** importing -- Lua's require()/package.path has no notion of "the
** calling file's directory", so this keeps one module string always
** meaning the same file everywhere, avoiding ambiguity a per-file
** relative scheme would introduce.
**
** A name with no matching <name>.lpp in the project is NOT an error:
** it may be a LuaJIT built-in (ffi, bit, jit, string.buffer), a plain
** .lua file or a C module, all of which Lua's own require() resolves
** at run time. depwalk simply skips it; a name that resolves to
** nothing anywhere fails at run time with Lua's standard "module 'x'
** not found" message.
**
** entry_ast is only read (its own imports are walked, like every
** other file's), never modified or freed here -- the caller still
** owns it and runs it normally afterward.
**
** Returns the .luapp-build directory path to add to package.path
** (caller must free()) if at least one project module was built.
** Returns NULL with *out_ok = 1 when there was nothing to build (no
** imports, or only imports of non-project modules -- not an error,
** and no .luapp-build directory is created), and NULL with *out_ok = 0
** when something failed (an invalid name, or a project module that
** could not be read, parsed or transpiled); a message is already
** printed to stderr in that case. */
char *luapp_resolve_dependencies(const char *entry_file, Node *entry_ast,
                                  int *out_ok);

#endif
