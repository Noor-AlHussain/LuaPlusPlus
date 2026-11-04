/*
** src/transpiler2/emitters/emit_class.h
** src/transpiler2/emitters/emit_class.c
** Lua++ Professional Transpiler v2 — Class / OOP Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Converts Lua++ OOP syntax to clean Lua metatables:
**
**   Class Player extends Entity
**     var hp   = 100
**     var name = "hero"
**
**     constructor(name, hp)
**       self.name = name
**       self.hp   = hp
**     end
**
**     func greet()
**       PRINT f"I am {self.name}"
**     end
**
**     static func create(name)
**       return new Player(name, 100)
**     end
**   end
**
** Generates:
**
**   -- Player : Entity
**   local Player = {}
**   Player.__index = Player
**   Player.__name  = "Player"
**   setmetatable(Player, {__index = Entity})
**
**   function Player.new(name, hp)
**       local self = setmetatable({}, Player)
**       self.hp   = 100
**       self.name = "hero"
**       self.name = name
**       self.hp   = hp
**       return self
**   end
**
**   function Player:greet()
**       print("I am " .. tostring(self.name))
**   end
**
**   function Player.create(name)
**       return Player.new(name, 100)
**   end
**
**   function Player:__tostring()
**       return "Player(" .. tostring(self.name) .. ")"
**   end
*/

#ifndef LUAPP_EMIT_CLASS_H
#define LUAPP_EMIT_CLASS_H

#include "../core/transpiler_core.h"

void emit_class_def(TranspilerCtx *ctx, ASTNode *node);
void emit_enum_def(TranspilerCtx *ctx, ASTNode *node);

#endif /* LUAPP_EMIT_CLASS_H */
