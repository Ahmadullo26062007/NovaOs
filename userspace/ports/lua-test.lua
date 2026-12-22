-- lua-test.lua: run by Lua 5.4 (lua.exe, built for Windows with mingw-w64)
-- on NovaOS: "run lua.exe /apps/lua-test.lua alpha". Phase 9.8.
local passed, failed = 0, 0
local function check(ok, what)
  if ok then passed = passed + 1 else failed = failed + 1 end
  print(("lua: %s: %s"):format(ok and "ok" or "FAILED", what))
end

print("lua: " .. _VERSION .. " on " .. (os.getenv("OS") or "?"))
check(arg and arg[1] == "alpha", "arg[1] = " .. tostring(arg and arg[1]))
check(string.format("%.3f %5.1e %d", math.pi, 12345.678, 42) == "3.142 1.2e+04 42",
      "string.format: " .. string.format("%.3f %5.1e %d", math.pi, 12345.678, 42))
check(math.type(2^53) == "float" and 7 // 2 == 3 and math.type(7 // 2) == "integer"
      and math.maxinteger == 9223372036854775807, "integers and floats")
local s, n = ("one two three"):gsub("(%w+)", "<%1>")
check(s == "<one> <two> <three>" and n == 3, "patterns: " .. s)
local t = {}
for i = 1, 1000 do t[i] = (i * 7919) % 1000 end
table.sort(t)
check(t[1] == 0 and t[1000] == 999 and #t == 1000, "table.sort of 1000 numbers")
local function counter()
  local c = 0
  return function() c = c + 1; return c end
end
local c1, c2 = counter(), counter()
c1(); c1()
check(c1() == 3 and c2() == 1, "closures")
local gen = coroutine.wrap(function() for i = 1, 5 do coroutine.yield(i * i) end end)
local sum = 0
for _ = 1, 5 do sum = sum + gen() end
check(sum == 55, "coroutines: sum of squares = " .. sum)
local ok, err = pcall(function() error({code = 42}) end)
check(not ok and type(err) == "table" and err.code == 42, "pcall + error object")
local ok2, msg = pcall(function() local x = nil; return x.field end)
check(not ok2 and msg:find("attempt to index") ~= nil, "runtime error message")
local V = setmetatable({}, {__add = function(a, b) return a.v + b.v end, __index = function() return 7 end})
check(V.anything == 7, "metatables")
check(utf8.char(72, 228, 8364) == "H\xC3\xA4\xE2\x82\xAC" and utf8.len("H\xC3\xA4\xE2\x82\xAC") == 3, "utf8")
check(string.unpack("<i4", string.pack("<i4", -2)) == -2, "string.pack/unpack")
local before = collectgarbage("count")
do local big = {} for i = 1, 100000 do big[i] = {i} end end
collectgarbage()
check(collectgarbage("count") < before + 1000, "garbage collector freed 100000 tables")
check(type(os.time()) == "number" and os.clock() >= 0, "os.time / os.clock")

-- files (on the FAT disk of the test)
local path = "C:\\disk0\\LUAFILE.TXT"
local f = assert(io.open(path, "w"))
f:write("lua on novaos\n", 123, "\n", ("x"):rep(5000), "\n")
f:close()
f = assert(io.open(path, "r"))
local l1, num = f:read("l", "n")
f:read("l")
local long = f:read("l")
f:close()
check(l1 == "lua on novaos" and num == 123 and #long == 5000, "io.open write + read back")
f = assert(io.open(path, "a")); f:write("appended\n"); f:close()
local lines = 0
for _ in io.lines(path) do lines = lines + 1 end
check(lines == 4, "append + io.lines: " .. lines .. " lines")
check(os.rename(path, "C:\\disk0\\LUAREN.TXT") and io.open(path) == nil, "os.rename")
check(os.remove("C:\\disk0\\LUAREN.TXT") and io.open("C:\\disk0\\LUAREN.TXT") == nil, "os.remove")

local function fib(k) if k < 2 then return k end return fib(k - 1) + fib(k - 2) end
local t0 = os.clock()
local r = fib(24)
check(r == 46368, ("fib(24) = %d in %.2f s"):format(r, os.clock() - t0))

if failed == 0 then print(("lua: all %d checks passed"):format(passed))
else print(("lua: %d of %d checks FAILED"):format(failed, passed + failed)) end
os.exit(failed == 0 and 0 or 1)
