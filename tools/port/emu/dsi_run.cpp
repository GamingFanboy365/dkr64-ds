// dsi-run: headless DSi homebrew runner on the melonDS core. See README.md in this directory.
//
// Derived from melonDS (Copyright 2016-2026 melonDS team) and distributed under the GNU General Public License,
// version 3 or later. It is a development tool: nothing in it is linked into the game.

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "Args.h"
#include "CRC32.h"
#include "DSi.h"
#include "FATStorage.h"
#include "DSi_SD.h"
#include "FreeBIOS.h"
#include "GPU.h"
#include "GPU_Soft.h"
#include "NDSCart.h"
#include "Platform.h"
#include "RTC.h"
#include "SPI.h"
#include "SPI_Firmware.h"
#include "SPU.h"

using namespace melonDS;
namespace fs = std::filesystem;

// ---------------------------------------------------------------- options

struct Options
{
    std::string rom, elf, input, wav, sd, csv, exitOn;
    std::map<u32, std::vector<std::string>> shots;
    u32 frames = 600;
    bool log = false, emulog = false, jit = false, profile = false, stats = false, noArgv = false, bootstub = false, powerIrq = false, threads = false, check = false, sdReadOnly = false, sdSlow = false, ds = false;
    u32 garbage = 0;
    u32 profileFrom = 0, profileTo = ~0u, profileLines = 40, samplePeriod = 1024;
};
static Options opt;

static const char* usageText =
"usage: dsi-run game.nds [options]\n"
"  --frames N            run N frames (default 600)\n"
"  --input FILE          input script: '120 press A', '130 release A', '200 tap START 5'; buttons join with +\n"
"  --shot FRAME:out.png  save both screens after that frame; repeatable\n"
"  --wav out.wav         record the sound output\n"
"  --log                 print what the guest writes to the no$gba debug channels\n"
"  --exit-on TEXT        stop successfully when a log line contains TEXT\n"
"  --profile[=A:B]       sample the ARM9 PC and print a histogram (optionally only for frames A..B)\n"
"  --profile-period N    ARM9 cycles between samples (default 1024)\n"
"  --elf FILE            ARM9 ELF for symbols (default: game.elf next to game.nds)\n"
"  --stats               print ARM9 busy/idle/stall ratios and cache statistics\n"
"  --csv FILE            the same, one line per frame\n"
"  --sd DIR              DIR is the console's SD card; the ROM is copied to it and started from there with argv,\n"
"                        as TWiLight Menu++ does. Files written by the guest appear in DIR at exit.\n"
"  --no-argv             with --sd, do not pass argv\n"
"  --power-irq           a tap on the power button does not restart the console by itself\n"
"  --bootstub            pretend that a loader waits for the program to end\n"
"  --sd IMAGE            the same with a file that is the image of a card, which must contain the program\n"
"  --ds                  DS mode with 4 MB of memory, as from a flashcard in a DS\n"
"  --sd-readonly         write-protected card\n"
"  --sd-slow             a slow card: 3 ms for each read command, 1 MB/s\n"
"  --garbage SEED        fill all memory with random numbers before the program is loaded, and leave registers as a\n"
"                        loader might, instead of clean\n"
"  --check               report what works here but not on the console: stale caches, unaligned accesses, 8 bit writes\n"
"                        to video memory, unwritten memory... (not with --jit); see docs/port/emulator.md\n"
"  --jit                 recompiler: faster, but no cache model, no memory protection faults, no profile\n"
"  --threads             draw 3D in a second thread\n"
"  --emulog              print melonDS's own messages\n"
"exit codes: 0 finished, 1 setup error, 2 usage, 3 guest crash or plat_panic(), 4 --exit-on text never seen\n";

[[noreturn]] static void usage(const char* what = nullptr)
{
    if (what) fprintf(stderr, "dsi-run: %s\n", what);
    fputs(usageText, stderr);
    exit(2);
}

// ---------------------------------------------------------------- symbols

struct Symbol { u32 addr, size; std::string name; };
static std::vector<Symbol> symbols, symbols7;

static void loadSymbols(const std::string& path, std::vector<Symbol>& symbols)
{
    std::ifstream f(path, std::ios::binary);
    std::vector<char> d((std::istreambuf_iterator<char>(f)), {});
    auto r32 = [&](size_t o) { u32 v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    auto r16 = [&](size_t o) { u16 v = 0; if (o + 2 <= d.size()) memcpy(&v, &d[o], 2); return v; };
    if (d.size() < 52 || memcmp(d.data(), "\177ELF\1\1", 6)) { fprintf(stderr, "dsi-run: %s: not a 32-bit ELF file\n", path.c_str()); return; }
    u32 shoff = r32(32); u16 shsize = r16(46), shnum = r16(48);
    for (int i = 0; i < shnum; i++)
    {
        size_t sh = shoff + (size_t)i * shsize;
        if (r32(sh + 4) != 2) continue; // SHT_SYMTAB
        u32 off = r32(sh + 16), size = r32(sh + 20), str = r32(shoff + (size_t)r32(sh + 24) * shsize + 16);
        for (u32 o = off; o + 16 <= off + size; o += 16)
        {
            u32 name = r32(o), value = r32(o + 4), sz = r32(o + 8);
            u8 type = o + 12 < d.size() ? d[o + 12] & 0xF : 0;
            if ((type != 2 && type != 0) || r16(o + 14) == 0 || r16(o + 14) >= 0xFFF0) continue;
            if (str + name >= d.size()) continue;
            const char* s = &d[str + name];
            if (!*s || *s == '$' || *s == '.') continue;
            symbols.push_back({value & ~1u, type == 2 ? sz : 0, s});
        }
    }
    std::stable_sort(symbols.begin(), symbols.end(), [](const Symbol& a, const Symbol& b) { return a.addr != b.addr ? a.addr < b.addr : a.size < b.size; });
}

static const Symbol* findSymbol(u32 addr, const std::vector<Symbol>& symbols = ::symbols)
{
    auto it = std::upper_bound(symbols.begin(), symbols.end(), addr, [](u32 a, const Symbol& s) { return a < s.addr; });
    if (it == symbols.begin()) return nullptr;
    --it;
    if (it->size ? addr >= it->addr + it->size : addr >= it->addr + 0x4000) return nullptr;
    return &*it;
}

static std::string symbolize(u32 addr, const std::vector<Symbol>& symbols = ::symbols)
{
    char buf[64];
    const Symbol* s = findSymbol(addr, symbols);
    if (!s) { snprintf(buf, sizeof(buf), "%08X", addr); return buf; }
    snprintf(buf, sizeof(buf), "%08X ", addr);
    std::string r = buf + s->name;
    snprintf(buf, sizeof(buf), "+0x%X", addr - s->addr);
    return r + buf;
}

// ---------------------------------------------------------------- state shared with the core's callbacks

static DSi* dsi;
static bool crashed, stopped, exitTextSeen;
static u32 panicFrame;
static std::string stopReason;
static u32 curFrame;
static std::string logLine[2];
static std::map<u32, u64> samples;
static u64 sampleCount;

static bool validCode(u32 a) { return (a >= 0x02000000 && a < 0x03000000) || (a >= 0x01FF0000 && a < 0x01FF8000); }

static void dumpCpu(int cpu, u32 pc)
{
    ARM& c = cpu ? (ARM&)dsi->ARM7 : (ARM&)dsi->ARM9;
    fprintf(stderr, "  pc  = %s\n  lr  = %s\n", symbolize(pc, cpu ? symbols7 : symbols).c_str(), symbolize(c.R[14], cpu ? symbols7 : symbols).c_str());
    for (int i = 0; i < 16; i++) fprintf(stderr, "  r%-2d = %08X%s", i, i == 15 ? pc : c.R[i], (i & 3) == 3 ? "\n" : "");
    fprintf(stderr, "  cpsr = %08X\n", c.CPSR);
    if (cpu) return;
    fprintf(stderr, "  return addresses on the stack (some may be stale):\n");
    int shown = 0;
    for (u32 i = 0, sp = c.R[13] & ~3; i < 1024 && shown < 24; i++, sp += 4)
    {
        u32 v = 0;
        if (!((sp >= 0x02000000 && sp < 0x03000000) || (sp >= 0x0C000000 && sp < 0x0D000000))) break; // also DTCM
        for (int b = 0; b < 4; b++) v |= dsi->ARM9.DebugRead8(sp + b) << (b*8);
        if (!validCode(v) || !findSymbol(v)) continue;
        // keep it only if the instruction before it is a call
        u32 a = v & ~1u, w = 0;
        for (int b = 0; b < 4; b++) w |= dsi->ARM9.DebugRead8(a - 4 + b) << (b*8);
        bool call = (v & 1) ? ((w >> 16) & 0xF800) == 0xF800 || ((w >> 16) & 0xF800) == 0xE800 || ((w >> 16) & 0xFF80) == 0x4780
                            : (w & 0x0F000000) == 0x0B000000 || (w & 0xFE000000) == 0xFA000000 || (w & 0x0FFFFFF0) == 0x012FFF30;
        if (!call) continue;
        fprintf(stderr, "    %08X: %s\n", sp, symbolize(v & ~1u).c_str());
        shown++;
    }
}

namespace melonDS::Platform
{
void SignalStop(StopReason reason, void*)
{
    stopped = true;
    stopReason = reason == PowerOff ? "the guest switched the console off" : reason == BadExceptionRegion ? "exception region not executable" : "stopped";
}

void GuestPrint(int cpu, const char* text)
{
    std::string& l = logLine[cpu];
    for (; *text; text++)
    {
        if (*text != '\n') { l += *text; continue; }
        if (opt.log) { printf("[%5u %s] %s\n", curFrame, cpu ? "arm7" : "arm9", l.c_str()); fflush(stdout); }
        if (l.rfind("PANIC", 0) == 0 && !panicFrame)
        {
            panicFrame = curFrame;
            if (!opt.log) fprintf(stderr, "%s\n", l.c_str());
        }
        if (!opt.exitOn.empty() && l.find(opt.exitOn) != std::string::npos) exitTextSeen = true;
        l.clear();
    }
}

void GuestException(int cpu, GuestExceptionKind kind, u32 pc, u32 addr)
{
    if (crashed) return;
    crashed = true;
    static const char* names[] = {"undefined instruction", "prefetch abort", "data abort"};
    fflush(stdout);
    fprintf(stderr, "dsi-run: guest crash in frame %u: ARM%d %s", curFrame, cpu ? 7 : 9, names[kind]);
    if (kind == Guest_DataAbort) fprintf(stderr, ", address %08X", addr);
    if (kind == Guest_Undefined) fprintf(stderr, ", opcode %08X", addr);
    fputc('\n', stderr);
    dumpCpu(cpu, pc);
}

// --check: each finding once for each place in the program, with a count at the end
struct Finding { u32 count, frame; };
static std::map<std::string, Finding> findings;
void GuestCheck(int cpu, const char* kind, u32 pc, u32 lr, u32 addr)
{
    if (!opt.check) return;
    const std::vector<Symbol>& s = cpu ? symbols7 : symbols;
    char a[24];
    snprintf(a, sizeof(a), "ARM%d ", cpu ? 7 : 9);
    std::string key = a + std::string(kind) + " at " + symbolize(pc, s) + ", called from " + symbolize(lr, s);
    if (findings[key].count++) return;
    findings[key].frame = curFrame;
    printf("[%5u check] %s, address %08X", curFrame, key.c_str(), addr);
    if (!cpu && findSymbol(addr)) printf(" (%s)", symbolize(addr).c_str());
    printf("\n");
    fflush(stdout);
}

void GuestSample(u32 pc, u32, bool)
{
    if (curFrame < opt.profileFrom || curFrame > opt.profileTo) return;
    samples[pc]++;
    sampleCount++;
}

// ---------------------------------------------------------------- host services for the core

static bool exists(const std::string& p) { std::error_code e; return fs::exists(p, e); }
std::string GetLocalFilePath(const std::string& f) { return f; }
FileHandle* OpenFile(const std::string& path, FileMode mode)
{
    bool there = exists(path);
    if ((mode & NoCreate) && !there) return nullptr;
    const char* m = (mode & Append) ? "a+b" : !(mode & Write) ? "rb" : ((mode & Preserve) && there) ? "r+b" : (mode & Read) ? "w+b" : "wb";
    return (FileHandle*)fopen(path.c_str(), m);
}
FileHandle* OpenLocalFile(const std::string& path, FileMode mode) { return OpenFile(path, mode); }
bool FileExists(const std::string& n) { return exists(n); }
bool LocalFileExists(const std::string& n) { return exists(n); }
bool CheckFileWritable(const std::string&) { return true; }
bool CheckLocalFileWritable(const std::string&) { return true; }
bool CloseFile(FileHandle* f) { return fclose((FILE*)f) == 0; }
bool IsEndOfFile(FileHandle* f) { return feof((FILE*)f) != 0; }
bool FileReadLine(char* s, int n, FileHandle* f) { return fgets(s, n, (FILE*)f) != nullptr; }
u64 FilePosition(FileHandle* f) { return ftello((FILE*)f); }
bool FileSeek(FileHandle* f, s64 o, FileSeekOrigin w) { return fseeko((FILE*)f, o, w == FileSeekOrigin::Start ? SEEK_SET : w == FileSeekOrigin::Current ? SEEK_CUR : SEEK_END) == 0; }
void FileRewind(FileHandle* f) { rewind((FILE*)f); }
u64 FileRead(void* d, u64 s, u64 c, FileHandle* f) { return fread(d, s, c, (FILE*)f); }
bool FileFlush(FileHandle* f) { return fflush((FILE*)f) == 0; }
u64 FileWrite(const void* d, u64 s, u64 c, FileHandle* f) { return fwrite(d, s, c, (FILE*)f); }
u64 FileWriteFormatted(FileHandle* f, const char* fmt, ...) { va_list a; va_start(a, fmt); int n = vfprintf((FILE*)f, fmt, a); va_end(a); return n < 0 ? 0 : n; }
u64 FileLength(FileHandle* f)
{
    off_t p = ftello((FILE*)f); fseeko((FILE*)f, 0, SEEK_END); u64 n = ftello((FILE*)f); fseeko((FILE*)f, p, SEEK_SET); return n;
}

void Log(LogLevel level, const char* fmt, ...)
{
    if (opt.check && level == Debug && !strncmp(fmt, "unknown", 7))
    {
        static std::map<std::string, int> seen;
        char s[160];
        va_list a; va_start(a, fmt); vsnprintf(s, sizeof(s), fmt, a); va_end(a);
        if (!seen[s]++) printf("[%5u check] access to %s", curFrame, s);
    }
    if (!strcmp(fmt, "BPTWL: soft-reset\n")) { stopped = true; stopReason = "the guest restarted the console"; }
    if (!opt.emulog || level == Debug) return;
    va_list a; va_start(a, fmt); fprintf(stderr, "melonDS: "); vfprintf(stderr, fmt, a); va_end(a);
}

struct Thread { std::thread t; };
Thread* Thread_Create(std::function<void()> f) { return new Thread{std::thread(f)}; }
void Thread_Free(Thread* t) { if (t->t.joinable()) t->t.detach(); delete t; }
void Thread_Wait(Thread* t) { if (t->t.joinable()) t->t.join(); }
struct Semaphore { std::mutex m; std::condition_variable c; int n = 0; };
Semaphore* Semaphore_Create() { return new Semaphore; }
void Semaphore_Free(Semaphore* s) { delete s; }
void Semaphore_Reset(Semaphore* s) { std::lock_guard<std::mutex> l(s->m); s->n = 0; }
void Semaphore_Wait(Semaphore* s) { std::unique_lock<std::mutex> l(s->m); s->c.wait(l, [&] { return s->n > 0; }); s->n--; }
bool Semaphore_TryWait(Semaphore* s, int ms)
{
    std::unique_lock<std::mutex> l(s->m);
    if (!s->c.wait_for(l, std::chrono::milliseconds(ms), [&] { return s->n > 0; })) return false;
    s->n--; return true;
}
void Semaphore_Post(Semaphore* s, int n) { { std::lock_guard<std::mutex> l(s->m); s->n += n; } s->c.notify_all(); }
struct Mutex { std::mutex m; };
Mutex* Mutex_Create() { return new Mutex; }
void Mutex_Free(Mutex* m) { delete m; }
void Mutex_Lock(Mutex* m) { m->m.lock(); }
void Mutex_Unlock(Mutex* m) { m->m.unlock(); }
bool Mutex_TryLock(Mutex* m) { return m->m.try_lock(); }
void Sleep(u64 us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
u64 GetUSCount() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
u64 GetMSCount() { return GetUSCount() / 1000; }

void WriteNDSSave(const u8*, u32, u32, u32, void*) {}
void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}
void MP_Begin(void*) {}
void MP_End(void*) {}
int MP_SendPacket(u8*, int, u64, void*) { return 0; }
int MP_RecvPacket(u8*, u64*, void*) { return 0; }
int MP_SendCmd(u8*, int, u64, void*) { return 0; }
int MP_SendReply(u8*, int, u64, u16, void*) { return 0; }
int MP_SendAck(u8*, int, u64, void*) { return 0; }
int MP_RecvHostPacket(u8*, u64*, void*) { return 0; }
u16 MP_RecvReplies(u8*, u64, u16, void*) { return 0; }
int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }
void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}
void Mic_Start(void*) {}
void Mic_Stop(void*) {}
int Mic_ReadInput(s16*, int, void*) { return 0; }
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }
bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0; }
DynamicLibrary* DynamicLibrary_Load(const char*) { return nullptr; }
void DynamicLibrary_Unload(DynamicLibrary*) {}
void* DynamicLibrary_LoadFunction(DynamicLibrary*, const char*) { return nullptr; }
}

// ---------------------------------------------------------------- output files

static void put32be(std::string& s, u32 v) { for (int i = 24; i >= 0; i -= 8) s += (char)(v >> i); }

static void savePng(const std::string& path)
{
    void *top = nullptr, *bottom = nullptr;
    if (!dsi->GPU.GetFramebuffers(&top, &bottom)) return;
    const int w = 256, h = 384;
    std::string raw;
    for (int y = 0; y < h; y++)
    {
        const u32* src = (const u32*)(y < 192 ? top : bottom) + (y % 192) * w;
        raw += '\0';
        for (int x = 0; x < w; x++) { u32 c = src[x]; raw += (char)(c >> 16); raw += (char)(c >> 8); raw += (char)c; }
    }
    std::string z = "\x78\x01";
    u32 a = 1, b = 0;
    for (u8 c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t p = 0; p < raw.size(); p += 65535)
    {
        size_t n = std::min<size_t>(65535, raw.size() - p);
        z += (char)(p + n == raw.size());
        z += (char)n; z += (char)(n >> 8); z += (char)~n; z += (char)(~n >> 8);
        z.append(raw, p, n);
    }
    put32be(z, (b << 16) | a);

    std::string out = "\x89PNG\r\n\x1a\n";
    auto chunk = [&](const char* type, const std::string& data)
    {
        put32be(out, data.size());
        std::string body = type + data;
        out += body;
        put32be(out, CRC32((const u8*)body.data(), body.size()));
    };
    std::string hdr;
    put32be(hdr, w); put32be(hdr, h); hdr += std::string("\x08\x02\0\0\0", 5);
    chunk("IHDR", hdr); chunk("IDAT", z); chunk("IEND", "");
    std::ofstream f(path, std::ios::binary);
    f.write(out.data(), out.size());
    if (!f) fprintf(stderr, "dsi-run: cannot write %s\n", path.c_str());
}

static void saveWav(const std::string& path, const std::vector<s16>& d, u32 rate)
{
    std::ofstream f(path, std::ios::binary);
    auto w32 = [&](u32 v) { f.write((char*)&v, 4); };
    auto w16 = [&](u16 v) { f.write((char*)&v, 2); };
    u32 bytes = d.size() * 2;
    f << "RIFF"; w32(36 + bytes); f << "WAVEfmt "; w32(16); w16(1); w16(2); w32(rate); w32(rate*4); w16(4); w16(16); f << "data"; w32(bytes);
    f.write((const char*)d.data(), bytes);
}

// ---------------------------------------------------------------- input

static std::map<u32, std::vector<std::pair<u32, bool>>> inputEvents;

static u32 buttonMask(std::string names)
{
    static const char* n[] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y", "LID", "POWER"};
    u32 m = 0;
    std::replace(names.begin(), names.end(), '+', ' ');
    std::istringstream ss(names);
    for (std::string s; ss >> s;)
    {
        std::transform(s.begin(), s.end(), s.begin(), ::toupper);
        int i = 0;
        while (i < 14 && s != n[i]) i++;
        if (i == 14) { fprintf(stderr, "dsi-run: unknown button %s\n", s.c_str()); exit(2); }
        m |= 1 << i;
    }
    return m;
}

static void loadInput(const std::string& path)
{
    std::ifstream f(path);
    if (!f) { fprintf(stderr, "dsi-run: cannot read %s\n", path.c_str()); exit(1); }
    int no = 0;
    for (std::string line; std::getline(f, line);)
    {
        no++;
        line = line.substr(0, line.find('#'));
        std::istringstream ss(line);
        u32 frame; std::string verb, names; u32 len = 4;
        if (!(ss >> frame)) { if (line.find_first_not_of(" \t\r") == std::string::npos) continue; }
        if (!(ss >> verb >> names) || (verb != "press" && verb != "release" && verb != "tap"))
        {
            fprintf(stderr, "dsi-run: %s:%d: expected 'FRAME press|release|tap BUTTONS [LENGTH]'\n", path.c_str(), no); exit(2);
        }
        ss >> len;
        u32 m = buttonMask(names);
        inputEvents[frame].push_back({m, verb != "release"});
        if (verb == "tap") inputEvents[frame + (len ? len : 1)].push_back({m, false});
    }
}

// ---------------------------------------------------------------- main

static std::string arg(int argc, char** argv, int& i)
{
    if (i + 1 >= argc) usage((std::string(argv[i]) + " needs a value").c_str());
    return argv[++i];
}

static void printProfile()
{
    std::map<std::string, u64> by;
    for (auto& [pc, n] : samples)
    {
        const Symbol* s = findSymbol(pc);
        char buf[32];
        if (!s) snprintf(buf, sizeof(buf), pc >= 0xFFFF0000 ? "(BIOS)" : "(%05Xxxx)", pc >> 12);
        by[s ? s->name + (s->addr < 0x02000000 ? "  [itcm]" : "") : buf] += n;
    }
    std::vector<std::pair<u64, std::string>> v;
    for (auto& [k, n] : by) v.push_back({n, k});
    std::sort(v.rbegin(), v.rend());
    printf("ARM9 profile: %llu samples, one every %u cycles; time spent halted is not sampled\n", (unsigned long long)sampleCount, opt.samplePeriod);
    double cum = 0;
    for (size_t i = 0; i < v.size() && i < opt.profileLines; i++)
    {
        double p = 100.0 * v[i].first / sampleCount;
        cum += p;
        printf("  %6.2f%% %6.2f%%  %s\n", p, cum, v[i].second.c_str());
    }
}

// What a loader leaves behind instead of the zeros of a fresh emulator
static void fillGarbage(u32 seed)
{
    u32 x = seed * 2654435761u | 1;
    auto fill = [&](void* p, size_t n)
    {
        for (size_t i = 0; i + 4 <= n; i += 4)
        {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            memcpy((u8*)p + i, &x, 4);
        }
    };
    fill(dsi->MainRAM, 0x1000000);
    fill(dsi->ARM9.ITCM, sizeof(dsi->ARM9.ITCM));
    fill(dsi->ARM9.DTCM, 0x4000);
    fill(dsi->SharedWRAM, dsi->SharedWRAMSize);
    fill(dsi->ARM7WRAM, dsi->ARM7WRAMSize);
    fill(dsi->NWRAM_A, 0x40000);
    fill(dsi->NWRAM_B, 0x40000);
    fill(dsi->NWRAM_C, 0x40000);
    GPU& g = dsi->GPU;
    fill(g.Palette, sizeof(g.Palette));
    fill(g.OAM, sizeof(g.OAM));
    for (auto& [p, n] : std::initializer_list<std::pair<u8*, size_t>>{{g.VRAM_A, sizeof(g.VRAM_A)}, {g.VRAM_B, sizeof(g.VRAM_B)},
        {g.VRAM_C, sizeof(g.VRAM_C)}, {g.VRAM_D, sizeof(g.VRAM_D)}, {g.VRAM_E, sizeof(g.VRAM_E)}, {g.VRAM_F, sizeof(g.VRAM_F)},
        {g.VRAM_G, sizeof(g.VRAM_G)}, {g.VRAM_H, sizeof(g.VRAM_H)}, {g.VRAM_I, sizeof(g.VRAM_I)}})
        fill(p, n);
}

// The same for the registers that a loader with a 3D menu and music may have used. DMA is stopped by any loader.
static void leftoverRegisters()
{
    auto w9 = [&](u32 a, u32 v) { dsi->ARM9Write32(0x04000000 + a, v); };
    auto w7 = [&](u32 a, u32 v) { dsi->ARM7Write32(0x04000000 + a, v); };
    for (u32 a = 8; a < 0x58; a += 4) if (a < 0x40 || a >= 0x48) { w9(a, 0x01230123); w9(0x1000 + a, 0x01230123); }
    w9(0x6C, 0x4010); w9(0x106C, 0x8010); // brightness
    dsi->ARM9Write8(0x04000240, 0x81); dsi->ARM9Write8(0x04000242, 0x84); dsi->ARM9Write8(0x04000248, 0x81);
    w9(0x60, 0x4FFF);                     // everything on, rear plane from memory
    w9(0x340, 31);
    for (u32 a = 0x330; a < 0x3C0; a += 4) if (a != 0x340 && a != 0x344 && a != 0x348 && a != 0x34C) w9(a, 0x7FFF3E1F);
    dsi->ARM9Write16(0x04000610, 0);
    for (u32 mode : {0, 1, 3})
    {
        w9(0x440, mode);
        for (int i = 0; i < 16; i++) w9(0x458, 0x1234 * (i + 1));
        w9(0x444, 0);
    }
    w9(0x440, 0); w9(0x444, 0);           // stack overflow
    w9(0x4A4, 0x3F00002F); w9(0x4A8, 0x2FFF1234); w9(0x4AC, 0x123); w9(0x580, 0x20201010);
    w9(0x100, 0x00C00000); w9(0x104, 0x00C30000); w9(0x10C, 0x00C10000); // timers with interrupts
    w9(0x280, 1); w9(0x2B0, 1);
    w7(0x500, 0x827F); w7(0x508, 0x8080);
    for (u32 c = 0; c < 16; c++)          // music goes on
    {
        w7(0x404 + c*16, 0x02100000); w7(0x408 + c*16, 0xFC00); w7(0x40C + c*16, 0x1000); w7(0x400 + c*16, 0x8840007F);
    }
    w7(0x100, 0x00C0FF00); w7(0x104, 0x00C4FF00);
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; i++)
    {
        std::string a = argv[i];
        if (a == "--frames") opt.frames = strtoul(arg(argc, argv, i).c_str(), nullptr, 0);
        else if (a == "--input") opt.input = arg(argc, argv, i);
        else if (a == "--shot")
        {
            std::string s = arg(argc, argv, i);
            size_t c = s.find(':');
            if (c == std::string::npos) usage("--shot needs FRAME:FILE");
            opt.shots[strtoul(s.c_str(), nullptr, 0)].push_back(s.substr(c + 1));
        }
        else if (a == "--wav") opt.wav = arg(argc, argv, i);
        else if (a == "--log") opt.log = true;
        else if (a == "--emulog") opt.emulog = true;
        else if (a == "--exit-on") opt.exitOn = arg(argc, argv, i);
        else if (a == "--profile") opt.profile = true;
        else if (a.rfind("--profile=", 0) == 0)
        {
            opt.profile = true;
            if (sscanf(a.c_str() + 10, "%u:%u", &opt.profileFrom, &opt.profileTo) < 1) usage("--profile=A:B");
        }
        else if (a == "--profile-period") opt.samplePeriod = std::max(1ul, strtoul(arg(argc, argv, i).c_str(), nullptr, 0));
        else if (a == "--profile-lines") opt.profileLines = strtoul(arg(argc, argv, i).c_str(), nullptr, 0);
        else if (a == "--elf") opt.elf = arg(argc, argv, i);
        else if (a == "--stats") opt.stats = true;
        else if (a == "--csv") opt.csv = arg(argc, argv, i);
        else if (a == "--sd") opt.sd = arg(argc, argv, i);
        else if (a == "--no-argv") opt.noArgv = true;
        else if (a == "--bootstub") opt.bootstub = true;
        else if (a == "--power-irq") opt.powerIrq = true;
        else if (a == "--jit") opt.jit = true;
        else if (a == "--sd-readonly") opt.sdReadOnly = true;
        else if (a == "--sd-slow") opt.sdSlow = true;
        else if (a == "--ds") opt.ds = true;
        else if (a == "--check") opt.check = true;
        else if (a == "--garbage") opt.garbage = std::max(1ul, strtoul(arg(argc, argv, i).c_str(), nullptr, 0));
        else if (a == "--threads") opt.threads = true;
        else if (a == "--help" || a == "-h") { fputs(usageText, stdout); return 0; }
        else if (a[0] == '-') usage(("unknown option " + a).c_str());
        else if (opt.rom.empty()) opt.rom = a;
        else usage("more than one ROM");
    }
    if (opt.rom.empty()) usage();
    if (opt.jit && opt.profile) usage("--profile does not work with --jit");
    if (opt.jit && opt.check) usage("--check does not work with --jit");

    std::ifstream f(opt.rom, std::ios::binary);
    std::vector<u8> rom((std::istreambuf_iterator<char>(f)), {});
    if (rom.size() < 0x1000) { fprintf(stderr, "dsi-run: cannot read %s\n", opt.rom.c_str()); return 1; }
    const NDSHeader& hdr = *(const NDSHeader*)rom.data();
    if (opt.ds) rom[0x12] = 0;
    else if (!hdr.IsDSi()) { fprintf(stderr, "dsi-run: %s is not a DSi mode ROM (unit code %d)\n", opt.rom.c_str(), hdr.UnitCode); return 1; }

    if (opt.elf.empty())
    {
        fs::path p = fs::path(opt.rom).replace_extension(".elf");
        if (fs::exists(p)) opt.elf = p.string();
    }
    if (!opt.elf.empty())
    {
        loadSymbols(opt.elf, symbols);
        std::string elf7 = fs::path(opt.elf).replace_extension(".arm7.elf").string();
        if (fs::exists(elf7)) loadSymbols(elf7, symbols7);
    }
    if (!opt.input.empty()) loadInput(opt.input);

    DSiArgs args;
    args.ARM9iBIOS = std::make_unique<DSiBIOSImage>(FreeBIOSGetTwlArm9());
    args.ARM7iBIOS = std::make_unique<DSiBIOSImage>(FreeBIOSGetTwlArm7());
    args.Firmware = Firmware(1);
    if (opt.jit) args.JIT = JITArgs(); else args.JIT = std::nullopt;

    std::string romName = "game.nds", sdImage;
    DSi_SDHost::SlowCard = opt.sdSlow;
    if (!opt.sd.empty() && fs::is_regular_file(opt.sd))
    {
        romName = fs::path(opt.rom).filename().string();
        args.DSiSDCard.emplace(opt.sd, 0, opt.sdReadOnly, std::nullopt);
    }
    else if (!opt.sd.empty())
    {
        fs::create_directories(opt.sd);
        romName = fs::path(opt.rom).filename().string();
        fs::path dst = fs::path(opt.sd) / romName;
        std::error_code e;
        if (!fs::equivalent(opt.rom, dst, e)) fs::copy_file(opt.rom, dst, fs::copy_options::overwrite_existing);
        while (opt.sd.size() > 1 && opt.sd.back() == '/') opt.sd.pop_back();
        sdImage = opt.sd + ".img";
        args.DSiSDCard.emplace(sdImage, 0, opt.sdReadOnly, opt.sd);
    }

    auto console = std::make_unique<DSi>(std::move(args));
    dsi = console.get();
    NDS::Current = dsi;
    dsi->GPU.SetRenderer(std::make_unique<SoftRenderer>(*dsi));
    RendererSettings rs{1, opt.threads, false, false};
    dsi->GPU.GetRenderer().SetRenderSettings(rs);

    auto cart = NDSCart::ParseROM(rom.data(), rom.size(), nullptr, std::nullopt);
    if (!cart) { fprintf(stderr, "dsi-run: melonDS rejects this ROM\n"); return 1; }
    // With --sd the program comes from the SD card and the cartridge slot is empty after the boot
    dsi->SetNDSCart(std::move(cart));
    dsi->Reset();
    dsi->RTC.SetDateTime(2009, 4, 3, 12, 0, 0);
    if (opt.garbage) fillGarbage(opt.garbage);
    std::vector<u8> before;
    if (opt.check) before.assign(dsi->MainRAM, dsi->MainRAM + 0x1000000);
    static_cast<melonDS::NDS*>(dsi)->SetupDirectBoot(romName);
    dsi->ARM9.CacheModel = !opt.jit;
    if (opt.profile) { dsi->ARM9.SamplePeriod = opt.samplePeriod; dsi->ARM9.SampleNext = opt.samplePeriod; }

    if (!opt.sd.empty())
    {
        dsi->EjectCart();
        if (!opt.noArgv)
        {
            // homebrew argv protocol; the string follows the ARM9 binaries as in nds-hb-menu
            std::string path = "sd:/" + romName;
            path.resize((path.size() + 4) & ~3u, '\0');
            u32 at = hdr.ARM9RAMAddress + hdr.ARM9Size;
            if (hdr.DSiARM9iSize) at = std::max(at, hdr.DSiARM9iRAMAddress + hdr.DSiARM9iSize);
            at = (at + 15) & ~15u;
            for (size_t i = 0; i < path.size(); i += 4) { u32 v; memcpy(&v, &path[i], 4); dsi->ARM9Write32(at + i, v); }
            dsi->ARM9Write32(0x02FFFE70, 0x5F617267);
            dsi->ARM9Write32(0x02FFFE74, at);
            dsi->ARM9Write32(0x02FFFE78, strlen(path.c_str()) + 1);
        }
    }
    if (opt.garbage) leftoverRegisters();
    if (opt.powerIrq)
    {
        // A tap on the power button is an interrupt for the program instead of an automatic restart
        dsi->I2C.GetBPTWL()->Write(0x12, false);
        dsi->I2C.GetBPTWL()->Write(0x01, false);
        dsi->I2C.GetBPTWL()->Write(0, true);
    }
    if (opt.bootstub)
    {
        // What nds-hb-menu leaves behind, see BlocksDS's "Exit to loader protocol". Instead of starting the loader, this one
        // writes a message to the no$gba register and waits.
        static const u32 stub[] = {
            0x74746F62 /* fixed up below */, 0, 0x02FF4018, 0x02FF4018, 0, 0,
            0xE59F000C, 0xE59F100C, 0xE5810000, 0xEAFFFFFE, 0xEAFFFFFE, 0x02FF4040, 0x04FFFA14, 0};
        for (u32 i = 0; i < sizeof(stub) / 4; i++) dsi->ARM9Write32(0x02FF4000 + i * 4, stub[i]);
        const char sig[] = "bootstub", text[] = "bootstub: back in the loader\n";
        for (u32 i = 0; i < 8; i++) dsi->MainRAM[0xFF4000 + i] = sig[i];
        memcpy(dsi->MainRAM + 0xFF4040, text, sizeof(text));
    }
    if (opt.check)
    {
        dsi->RAMWritten.assign(0x1000000, 0);
        for (u32 i = 0; i < 0x1000000; i++) dsi->RAMWritten[i] = before[i] != dsi->MainRAM[i];
        auto loaded = [&](u32 at, u32 size) { for (u32 i = 0; i < size; i++) dsi->RAMWritten[(at + i) & 0xFFFFFF] = 1; };
        loaded(hdr.ARM9RAMAddress, hdr.ARM9Size);
        loaded(hdr.ARM7RAMAddress, hdr.ARM7Size);
        if (hdr.DSiARM9iSize) loaded(hdr.DSiARM9iRAMAddress, hdr.DSiARM9iSize);
        if (hdr.DSiARM7iSize) loaded(hdr.DSiARM7iRAMAddress, hdr.DSiARM7iSize);
        loaded(0x02FFE000, 0x1000); // the header
        loaded(0x02FFFE00, 0x170);
        loaded(0x02FFFE70, 12);     // argv
        dsi->HwChecks = true;
    }
    dsi->Start();

    FILE* csv = opt.csv.empty() ? nullptr : fopen(opt.csv.c_str(), "w");
    if (csv) fprintf(csv, "frame,busy_pct,idle_pct,gxstall_pct,dma_pct,instructions,icache_misses,dcache_misses,buffered_writes,writebuffer_stall,interlock\n");

    std::vector<s16> audio;
    u32 keys = 0, lastKeys = 0, frames = 0;
    bool asleep = false;
    ARMv5& c = dsi->ARM9;
    struct Snap { u64 t, idle, gx, dma, ins, ic, dc, wr, ws, il; };
    auto snap = [&] { return Snap{dsi->ARM9Timestamp, dsi->StatIdle9, dsi->StatGXStall9, dsi->StatDMA9, c.StatInstrs, c.StatICMiss, c.StatDCMiss, c.StatWrites, c.StatWBStall, c.StatInterlock}; };
    Snap first = snap(), prev = first;
    auto wall = std::chrono::steady_clock::now();

    for (curFrame = 1; curFrame <= opt.frames && !crashed && !stopped && !exitTextSeen; curFrame++)
    {
        auto ev = inputEvents.find(curFrame);
        if (ev != inputEvents.end())
            for (auto& [m, down] : ev->second) keys = down ? keys | m : keys & ~m;
        dsi->SetKeyMask(~keys & 0xFFF);
        if ((keys ^ lastKeys) & 0x1000) dsi->SetLidClosed(keys & 0x1000);
        if (keys & 0x2000) dsi->I2C.GetBPTWL()->SetPowerButtonHeld(curFrame / 60.0);
        else if (lastKeys & 0x2000) dsi->I2C.GetBPTWL()->SetPowerButtonReleased(curFrame / 60.0);
        lastKeys = keys;
        dsi->RunFrame();
        frames++;
        // Sleep mode stops the clock. On a real console, an ARM9 that is running then crashes.
        bool sleeps = dsi->CPUStop & CPUStop_Sleep;
        if (sleeps != asleep)
        {
            asleep = sleeps;
            fprintf(stderr, "dsi-run: %s in frame %u; ARM9 %s at %s\n", sleeps ? "asleep" : "awake", curFrame,
                c.Halted ? "halted" : "RUNNING", symbolize(c.R[15]).c_str());
        }
        // plat_panic(): leave it time to draw its message
        if (panicFrame && curFrame >= panicFrame + 3) { crashed = true; fprintf(stderr, "dsi-run: guest panic in frame %u\n", panicFrame); }

        s16 buf[4096*2];
        for (int n; (n = dsi->SPU.ReadOutput(buf, 4096)) > 0;)
            if (!opt.wav.empty()) audio.insert(audio.end(), buf, buf + n*2);

        auto sh = opt.shots.find(curFrame);
        if (sh != opt.shots.end()) for (auto& p : sh->second) savePng(p);
        if (csv)
        {
            Snap s = snap();
            double t = (double)(s.t - prev.t) / 100;
            if (t > 0)
                fprintf(csv, "%u,%.2f,%.2f,%.2f,%.2f,%llu,%llu,%llu,%llu,%llu,%llu\n", curFrame,
                    100 - (s.idle - prev.idle + s.gx - prev.gx + s.dma - prev.dma) / t, (s.idle - prev.idle) / t, (s.gx - prev.gx) / t, (s.dma - prev.dma) / t,
                    (unsigned long long)(s.ins - prev.ins), (unsigned long long)(s.ic - prev.ic), (unsigned long long)(s.dc - prev.dc),
                    (unsigned long long)(s.wr - prev.wr), (unsigned long long)(s.ws - prev.ws), (unsigned long long)(s.il - prev.il));
            prev = s;
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall).count();
    for (int i = 0; i < 2; i++) if (!logLine[i].empty()) Platform::GuestPrint(i, "\n");
    if (csv) fclose(csv);

    // the state at the end is useful whatever the reason for stopping
    for (auto& [n, paths] : opt.shots)
        if (n > frames) { fprintf(stderr, "dsi-run: frame %u was not reached; the screenshot shows frame %u\n", n, frames); for (auto& p : paths) savePng(p); }
    if (!opt.wav.empty()) saveWav(opt.wav, audio, 48000);

    if (opt.stats)
    {
        Snap s = snap();
        double t = (double)(s.t - first.t) / 100;
        printf("%u frames in %.2f s (%.1f fps, %s)\n", frames, secs, frames / secs, opt.jit ? "recompiler" : "interpreter with cache model");
        printf("ARM9: busy %.1f%%, idle %.1f%%, waiting for the geometry FIFO %.1f%%, stopped by DMA %.1f%%\n",
            100 - (s.idle + s.gx + s.dma) / t, s.idle / t, s.gx / t, s.dma / t);
        if (!opt.jit)
            printf("per frame: %.0f instructions, %.0f I-cache misses, %.0f D-cache misses, %.0f buffered writes, %.0f cycles write buffer stall, %.0f cycles interlock\n",
                (double)(s.ins - first.ins) / frames, (double)s.ic / frames, (double)s.dc / frames, (double)s.wr / frames, (double)s.ws / frames, (double)s.il / frames);
        printf("ARM9 pc at the end: %s\n", symbolize(c.R[15]).c_str());
    }
    if (opt.profile && sampleCount) printProfile();
    if (opt.check)
    {
        printf("check: %zu findings\n", Platform::findings.size());
        for (auto& [k, f] : Platform::findings) printf("  %8u x from frame %u: %s\n", f.count, f.frame, k.c_str());
        printf("lowest stack pointers in DTCM: main %08X, interrupt handlers %08X, irq %08X, svc %08X\n", c.MinSP[0x1F], c.MinSP[0x1B], c.MinSP[0x12], c.MinSP[0x13]);
        printf("latest line on which the 3D engine got its textures back: %u; GXSTAT %08X, DISP3DCNT %08X\n", dsi->TexRemapLine,
            dsi->GPU.GPU3D.Read32(0x04000600), dsi->GPU.GPU3D.Read32(0x04000060));
    }
    if (stopped) fprintf(stderr, "dsi-run: %s in frame %u\n", stopReason.c_str(), frames);

    fflush(stdout);
    int code = crashed ? 3 : (!opt.exitOn.empty() && !exitTextSeen) ? 4 : 0;
    console.reset(); // writes the SD card back to its folder
    if (!sdImage.empty()) { std::error_code e; fs::remove(sdImage, e); fs::remove(sdImage + ".idx", e); }
    return code;
}
