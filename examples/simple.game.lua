local function _luapp_array(t)
    return setmetatable(t or {}, {
        __index = {
            push = function(self, v)
                self[#self + 1] = v
            end,
            pop = function(self)
                if #self == 0 then return nil end
                local v = self[#self]
                self[#self] = nil
                return v
            end,
            len = function(self) return #self end,
            contains = function(self, v)
                for _, x in ipairs(self) do
                    if x == v then return true end
                end
                return false
            end,
            get = function(self, i) return self[i] end,
            set = function(self, i, v) self[i] = v end,
            clear = function(self)
                for i = #self, 1, -1 do self[i] = nil end
            end,
            sum = function(self)
                local s = 0
                for _, v in ipairs(self) do s = s + v end
                return s
            end,
            forEach = function(self, fn)
                for i, v in ipairs(self) do fn(v, i) end
            end,
            map = function(self, fn)
                local r = {}
                for i, v in ipairs(self) do r[i] = fn(v, i) end
                return _luapp_array(r)
            end,
            filter = function(self, fn)
                local r = {}
                for _, v in ipairs(self) do
                    if fn(v) then r[#r+1] = v end
                end
                return _luapp_array(r)
            end,
            indexOf = function(self, v)
                for i, x in ipairs(self) do
                    if x == v then return i end
                end
                return -1
            end,
            remove = function(self, i)
                table.remove(self, i)
            end,
            first = function(self) return self[1] end,
            last = function(self) return self[#self] end,
            sort = function(self, cmp) table.sort(self, cmp) return self end,
            size = 0,
        },
        __len = function(self) return #self end,
    })
end

local function Array(...)
    return _luapp_array({...})
end

ArrayList = nil
do
    ArrayList = {}
    ArrayList.__index = {
        push     = function(self, v) self._data[#self._data+1] = v; self.size = #self._data end,
        pop      = function(self) local v = self._data[#self._data]; self._data[#self._data] = nil; self.size = #self._data; return v end,
        get      = function(self, i) return self._data[i] end,
        set      = function(self, i, v) self._data[i] = v end,
        clear    = function(self) self._data = {}; self.size = 0 end,
        contains = function(self, v) for _, x in ipairs(self._data) do if x == v then return true end end return false end,
        sum      = function(self) local s = 0; for _, v in ipairs(self._data) do s = s + v end; return s end,
        forEach  = function(self, fn) for i, v in ipairs(self._data) do fn(v, i) end end,
        map      = function(self, fn) local r = ArrayList.new(); for i, v in ipairs(self._data) do r:push(fn(v, i)) end; return r end,
        filter   = function(self, fn) local r = ArrayList.new(); for _, v in ipairs(self._data) do if fn(v) then r:push(v) end end; return r end,
        indexOf  = function(self, v) for i, x in ipairs(self._data) do if x == v then return i end end return -1 end,
        remove   = function(self, i) table.remove(self._data, i); self.size = #self._data end,
        first    = function(self) return self._data[1] end,
        last     = function(self) return self._data[#self._data] end,
        sort     = function(self, cmp) table.sort(self._data, cmp) return self end,
        toArray  = function(self) return self._data end,
    }
    ArrayList.__index.size = 0
    function ArrayList.new()
        local obj = setmetatable({_data = {}, size = 0}, ArrayList)
        return obj
    end
    setmetatable(ArrayList, {__call = function(_, ...) return ArrayList.new(...) end})
end

local function push(t, v) t[#t + 1] = v end
local function pop(t)
    if #t == 0 then return nil end
    local v = t[#t]; t[#t] = nil; return v
end
local function len(t) return #t end

local floor   = math.floor
local ceil    = math.ceil
local abs     = math.abs
local sqrt    = math.sqrt
local sin     = math.sin
local cos     = math.cos
local max     = math.max
local min     = math.min
local random  = math.random
local pow     = math.pow or function(b,e) return b^e end
local atan    = math.atan or math.atan2
local log     = math.log
local exp     = math.exp
local tan     = math.tan

local function strlen(s) return #s end
local function strsub(s,i,j) return string.sub(s,i,j) end
local function strupper(s) return string.upper(s) end
local function strlower(s) return string.lower(s) end
local function strfind(s,p) return string.find(s,p) end
local function strformat(f,...) return string.format(f,...) end

local function typeof(v)
    if type(v) == "table" and v.__type then
        return v.__type
    end
    return type(v)
end

local function instanceof(obj, cls)
    if type(obj) ~= "table" then return false end
    local mt = getmetatable(obj)
    while mt do
        if mt == cls then return true end
        local parent_mt = getmetatable(mt)
        mt = parent_mt and parent_mt.__index
    end
    return false
end

local _luapp_events = (function()
    local handlers = {}
    local function on(name, fn)
        handlers[name] = handlers[name] or {}
        table.insert(handlers[name], {fn=fn, once=false})
    end
    local function once(name, fn)
        handlers[name] = handlers[name] or {}
        table.insert(handlers[name], {fn=fn, once=true})
    end
    local function emit(name, data)
        local hs = handlers[name]
        if not hs then return end
        local alive = {}
        for _, h in ipairs(hs) do
            h.fn(data)
            if not h.once then
                alive[#alive+1] = h
            end
        end
        handlers[name] = alive
    end
    local function off(name, fn)
        local hs = handlers[name]
        if not hs then return end
        for i = #hs, 1, -1 do
            if hs[i].fn == fn then
                table.remove(hs, i)
            end
        end
    end
    return {on=on, once=once, emit=emit, off=off}
end)()

local __MAIN__ = (select('#', ...) == 0)


local Enemy = {}
Enemy.__index = Enemy
Enemy.__name = "Enemy"

function Enemy.new()
    local self = setmetatable({}, Enemy)
    self.name = "Goblin"
    self.health = 50
    self.damage = 10
    self.reward = 100
    return self
end

function Enemy:attack(target)
    target.health = (target.health - self.damage)
    print(tostring(self.name) .. " attacks! Target HP: " .. tostring(target.health))
end

function Enemy:takeDamage(amount)
    self.health = (self.health - amount)
    print(tostring(self.name) .. " takes " .. tostring(amount) .. " damage. HP: " .. tostring(self.health))
end

function Enemy:__tostring()
    return "Enemy(" .. tostring(self) .. ")"
end

Enemy.__type = "Enemy"
setmetatable(Enemy, {__call = function(_, ...) return Enemy.new(...) end})


local Player = {}
Player.__index = Player
Player.__name = "Player"

function Player.new()
    local self = setmetatable({}, Player)
    self.name = "Hero"
    self.health = 100
    self.attack = 25
    self.defense = 5
    self.score = 0
    return self
end

function Player:strike(enemy)
    enemy:takeDamage(self.attack)
    if (enemy.health <= 0) then
        self.score = (self.score + 100)
        print(tostring(enemy.name) .. " defeated! Score: " .. tostring(self.score))
    end
end

function Player:__tostring()
    return "Player(" .. tostring(self) .. ")"
end

Player.__type = "Player"
setmetatable(Player, {__call = function(_, ...) return Player.new(...) end})

_luapp_events.on("battle.start", function()
    print("=== Battle Begin ===")
end)
_luapp_events.on("battle.end", function()
    print("=== Battle Over ===")
end)
_luapp_events.emit("battle.start")
local hero = Player()
local enemy = Enemy()
hero:strike(enemy)
enemy:attack(hero)
hero:strike(enemy)
_luapp_events.emit("battle.end")
print("Final score: " .. tostring(hero.score))
