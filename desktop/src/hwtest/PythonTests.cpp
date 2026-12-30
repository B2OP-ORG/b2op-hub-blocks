#include "TestList.h"

#include "base/Strings.h"
#include "device/ErrorKeys.h"
#include "docs/Library.h"
#include "hwtest/ApiNames.h"

#include <fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <span>
#include <thread>

namespace b2op::hwtest
{

using namespace std::chrono_literals;

namespace
{

std::string console(Context& t)
{
    (void)t.takeOutput();
    t.need(t.execute("print('two', 1+1)"));
    t.waitForOutput("two 2");
    t.need(t.execute("40+2")); // shows the result, like every interactive Python
    t.waitForOutput("42");
    t.need(t.execute("_hwtest = 'kept'"));
    t.check(t.value("_hwtest") == "'kept'", "the variable has gone");
    t.need(t.execute("del _hwtest"));
    const std::string detail = t.refused(t.execute("1/0"), "1/0", "ZeroDivisionError");
    t.refused(t.execute("1+"), "half an expression", "SyntaxError");
    t.need(t.hub().ping());
    return {};
}

std::string values(Context& t)
{
    const std::pair<const char*, std::string> expressions[] = {
        {"6*7", "42"},
        {"1/4", "0.25"},
        {"(1, 'a', None, True)", "(1, 'a', None, True)"},
        {"2**70", "1180591620717411303424"},
        {"b'\\x00\\xff'", "b'\\x00\\xff'"},
        {"'Árvíz 🤖' == '\\xc1rv\\xedz \\U0001f916'", "True"},
        {"'x' * 600", "'" + std::string(600, 'x') + "'"},
    };
    for (const auto& [expression, wanted] : expressions)
    {
        const std::string value = t.value(expression);
        t.check(value == wanted, "{} is {}", expression, value.substr(0, 100));
    }
    t.refused(t.hub().evaluate("missing_name"), "a missing name", "NameError");
    return {};
}

std::string interrupt(Context& t)
{
    base::Result<> result;
    const auto start = Clock::now();
    bool stopped = false;
    {
        const std::jthread stopper([&] {
            std::this_thread::sleep_for(500ms);
            stopped = t.hub().stopProgram().has_value();
        });
        // Ends by itself, because otherwise nothing could be done with the hub any more.
        result = t.execute("exec('import time\\nt=time.ticks_ms()\\n"
                           "while time.ticks_diff(time.ticks_ms(),t)<5000: pass',{})");
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    t.check(stopped, "the hub did not accept the stop request");
    if (!result && result.error().key != device::errors::kHub)
        t.need(result);
    t.check(seconds < 3, "the hub ignores the stop request");
    t.check(t.value("1+1") == "2", "Python does not work afterwards");
    return {};
}

std::string memory(Context& t)
{
    const std::string text = t.python("import gc\n"
                                      "gc.collect()\n"
                                      "f=gc.mem_free()\n"
                                      "assert f>15000,'only %d bytes are free'%f\n"
                                      "b=bytearray(8192)\n"
                                      "for i in range(len(b)): b[i]=i&255\n"
                                      "assert all(b[i]==i&255 for i in range(len(b))),'the memory is bad'\n"
                                      "del b\n"
                                      "gc.collect()\n"
                                      "print(f//1000,'kB free of',(f+gc.mem_alloc())//1000,end='')");
    return text + " kB";
}

std::string imports(Context& t)
{
    // One at a time: together they need more memory than a small board has.
    std::string missing;
    for (const char* name :
         {"array", "asyncio", "binascii", "collections", "errno", "esp32",       "gc",       "hashlib", "hub",
          "io",    "json",    "lpf2",     "machine",     "math",  "micropython", "neopixel", "os",      "random",
          "re",    "remote",  "select",   "struct",      "sys",   "_thread",     "time"})
    {
        const base::Result<> imported = t.execute(fmt::format("import {0}; del {0}", name));
        if (!imported && imported.error().key != device::errors::kHub)
            t.need(imported);
        if (!imported)
            missing += (missing.empty() ? "" : ", ") + std::string(name);
    }
    t.check(missing.empty(), "missing: {}", missing);
    return {};
}

/// Every name of the hub's own modules, against the stubs that the editor completes and explains.
std::string names(Context& t)
{
    const auto stubs =
        t.need(docs::loadReference(t.options().stubs, {.roots = {"hub", "lpf2", "machine", "remote"}, .titles = {}}));
    const NameCheck result = checkNames(*stubs, [&](const std::string& path) {
        // Not dir() for a module: `remote` has a value for every name.
        const std::string printed = t.python(fmt::format("import sys,{}\nm={}\n"
                                                         "print(*(m.__dict__ if isinstance(m,type(sys)) else dir(m)))",
                                                         path.substr(0, path.find('.')), path));
        std::vector<std::string> found;
        for (const std::string_view name : base::split(printed, ' '))
        {
            if (!name.empty())
                found.emplace_back(name);
        }
        return found;
    });
    const auto list = [](const std::vector<std::string>& all) {
        constexpr std::size_t kMost = 30;
        const std::span<const std::string> shown(all.data(), std::min(all.size(), kMost));
        return fmt::format("{}{}", fmt::join(shown, ", "),
                           all.size() > kMost ? fmt::format(" and {} more", all.size() - kMost) : "");
    };
    std::string problems;
    if (!result.notOnHub.empty())
        problems = "not on the hub: " + list(result.notOnHub);
    if (!result.notInStubs.empty())
        problems += (problems.empty() ? "" : "; ") + ("not in the stubs: " + list(result.notInStubs));
    t.check(problems.empty(), "{}", problems);
    std::string note = fmt::format("{} names", result.found);
    if (!result.missingHere.empty())
        note += "; this board has no " + list(result.missingHere);
    return note;
}

std::string library(Context& t)
{
    t.python("import json,struct,re,hashlib,binascii,math\n"
             "x={'a':[1,2.5,None,'\\u0151'],'b':True}\n"
             "assert json.loads(json.dumps(x))==x,'json'\n"
             "assert struct.unpack('<hIf',struct.pack('<hIf',-2,7,.5))==(-2,7,.5),'struct'\n"
             "assert re.match('(\\\\w+)=(\\\\d+)','speed=40').group(2)=='40','re'\n"
             "h=binascii.hexlify(hashlib.sha256(b'abc').digest())\n"
             "assert h[:16]==b'ba7816bf8f01cfea','sha256'\n"
             "assert abs(math.sin(math.pi/6)-.5)<1e-5,'math'\n");
    t.python("import asyncio\n"
             "r=[]\n"
             "async def f(n):\n"
             " for i in range(3):\n"
             "  r.append(n)\n"
             "  await asyncio.sleep_ms(10)\n"
             "async def g(): await asyncio.gather(f(1),f(2))\n"
             "asyncio.run(g())\n"
             "assert r==[1,2]*3,'asyncio: '+str(r)\n");
    t.python("import random\n"
             "assert len({random.getrandbits(30) for i in range(20)})>15,'random'\n");
    return {};
}

std::string files(Context& t)
{
    const std::string code = fmt::format("import os\n"
                                         "p='{}/python.txt'\n"
                                         "with open(p,'w') as f: f.write('one\\ntwo\\n')\n"
                                         "with open(p,'a') as f: f.write('three\\n')\n"
                                         "with open(p) as f: l=[x.strip() for x in f]\n"
                                         "assert l==['one','two','three'],str(l)\n"
                                         "assert os.stat(p)[6]==14,'size'\n"
                                         "assert 'python.txt' in os.listdir('{}'),'list'\n",
                                         t.folder(), t.folder());
    t.python(code);
    const device::Bytes content = t.need(t.hub().readFile(t.path("python.txt")));
    t.check(device::asText(content) == "one\ntwo\nthree\n", "the computer reads something else");
    t.need(t.hub().remove(t.path("python.txt")));
    return {};
}

std::string chip(Context& t)
{
    std::string id = t.hub().hello().chipId;
    std::ranges::transform(id, id.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string unique = t.value("__import__('machine').unique_id().hex()");
    t.check(unique == "'" + id + "'", "machine.unique_id() is {}, HELLO says {}", unique, id);
    return t.python("import machine,os\n"
                    "f=machine.freq()\n"
                    "if type(f) is tuple: f=f[0]\n"
                    "assert f>=20000000,'clock %d'%f\n"
                    "print(os.uname().machine,f//1000000,'MHz, MicroPython',os.uname().release,end='')");
}

std::string timers(Context& t)
{
    return t.python("import machine,time\n"
                    "a=time.ticks_us()\n"
                    "time.sleep_ms(200)\n"
                    "d=time.ticks_diff(time.ticks_us(),a)\n"
                    "assert 199000<d<230000,'200 ms took %d us'%d\n"
                    "n=[0]\n"
                    "def f(t): n[0]+=1\n"
                    "m=machine.Timer(0)\n"
                    "m.init(period=20,callback=f)\n"
                    "time.sleep_ms(410)\n"
                    "m.deinit()\n"
                    "assert 17<=n[0]<=21,'%d of 20 timer calls'%n[0]\n"
                    "k=n[0]\n"
                    "time.sleep_ms(60)\n"
                    "assert n[0]==k,'the timer does not stop'\n"
                    "print('200 ms took %.1f ms, %d of 20 timer calls'%(d/1000,k),end='')");
}

std::string temperature(Context& t)
{
    return t.python("import esp32\n"
                    "if hasattr(esp32,'mcu_temperature'): c=esp32.mcu_temperature()\n"
                    "elif hasattr(esp32,'raw_temperature'): c=(esp32.raw_temperature()-32)/1.8\n"
                    "else: c=None\n"
                    "assert c is None or -20<c<110,'%s degrees'%c\n"
                    "print('no sensor' if c is None else '%d C'%c,end='')");
}

constexpr Test kTests[] = {
    {"python", "console", console, {.python = true}},
    {"python", "values", values, {.python = true}},
    {"python", "interrupt", interrupt, {.python = true}},
    {"python", "memory", memory, {.python = true}},
    {"python", "imports", imports, {.python = true}},
    {"python", "names", names, {.python = true}},
    {"python", "library", library, {.python = true}},
    {"python", "files", files, {.python = true}},
    {"python", "chip", chip, {.python = true}},
    {"python", "timers", timers, {.python = true}},
    {"python", "temperature", temperature, {.python = true}},
};

} // namespace

std::span<const Test> pythonTests()
{
    return kTests;
}

} // namespace b2op::hwtest
