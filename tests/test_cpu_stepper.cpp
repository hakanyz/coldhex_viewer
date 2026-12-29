#include "FakeCpu.h"

#include "core/CpuControl.h"
#include "core/CpuStepper.h"
#include "core/ElfSymbolParser.h"

#include <QElapsedTimer>
#include <QtTest>

#include <map>
#include <memory>

namespace {

constexpr std::uint16_t Nop = 0xBF00;
constexpr std::uint16_t Decrement = 0x3801; // SUBS R0, #1
constexpr std::uint16_t Return = 0x4770;    // BX LR
constexpr std::uint16_t PushLink = 0xB500;
constexpr std::uint16_t PopReturn = 0xBD00;

std::uint16_t branch(std::uint32_t from, std::uint32_t to, std::uint16_t code)
{
    const std::uint32_t mask = code == 0xE000 ? 0x7FF : 0xFF;
    return static_cast<std::uint16_t>(code | (((to - from - 4) / 2) & mask));
}
std::uint16_t always(std::uint32_t from, std::uint32_t to) { return branch(from, to, 0xE000); }
std::uint16_t ifZero(std::uint32_t from, std::uint32_t to) { return branch(from, to, 0xD000); }
std::uint16_t ifNotZero(std::uint32_t from, std::uint32_t to) { return branch(from, to, 0xD100); }

constexpr std::uint32_t Main = 0x08000100;
constexpr std::uint32_t Caller = 0x08000200;
constexpr std::uint32_t Leaf = 0x08000220;
constexpr std::uint32_t Jumper = 0x08000240;
constexpr std::uint32_t Handler = 0x08000280;
constexpr std::uint32_t Recursive = 0x080002A0;
constexpr std::uint32_t Library = 0x08000300; // without source code

} // namespace

// Steps in the source code, on a processor that executes a small program.
class TestCpuStepper : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void goesToTheNextLine();
    void stepsOverCalls();
    void stepsIntoCalls();
    void stepsOutOfFunctions();
    void completesTheLineOfTheCaller();
    void followsJumpsToFunctions();
    void stepsOverRecursion();
    void stepsOutOfRecursion();
    void endsInLoops();
    void letsInterruptsRun();
    void leavesInterrupts();
    void stopsAtBreakpoints();
    void needsABreakpoint();
    void knowsNoCaller();
    void canBeCancelled();
    void survivesLostLink();
    void stepsSingleInstructions();
    void readsRegisters();
    void readsFramesOfPrograms();

private:
    void code(std::uint32_t address, const std::vector<std::uint16_t> &halves)
    {
        m_cpu->setCode(address, halves);
        for (std::size_t i = 0; i < halves.size(); ++i) {
            m_flash.data[address - m_flash.range.address + 2 * i] = halves[i] & 0xFF;
            m_flash.data[address - m_flash.range.address + 2 * i + 1] = halves[i] >> 8;
        }
    }
    void call(std::uint32_t from, std::uint32_t to, std::uint16_t second = 0xF800) // or B.W
    {
        const std::uint32_t offset = to - from - 4;
        code(from, {static_cast<std::uint16_t>(0xF000 | ((offset >> 12) & 0x3FF)),
                    static_cast<std::uint16_t>(second | ((offset >> 1) & 0x7FF))});
    }
    CpuStepper::Progress step(StepKind kind)
    {
        CpuStepper stepper(*m_cpu, *m_control, m_symbols, kind);
        for (int i = 0; i < 500; ++i) {
            const CpuStepper::Progress progress = stepper.advance(std::chrono::milliseconds(10));
            if (progress.state != CpuStepper::State::Working) {
                return progress;
            }
        }
        return {};
    }
    // The line after a step that worked, otherwise 0.
    int lineAfter(StepKind kind)
    {
        if (step(kind).state != CpuStepper::State::Done || !m_cpu->isHalted()
            || m_cpu->doInterruptsWait()) {
            return 0;
        }
        return line();
    }
    int line() const
    {
        return static_cast<int>(
            m_symbols->locationOf(m_cpu->pc()).value_or(SourceLocation{}).line);
    }

    std::unique_ptr<FakeCpu> m_cpu;
    std::unique_ptr<CpuControl> m_control;
    MemoryRegion m_flash;
    std::shared_ptr<const ElfSymbols> m_symbols;
};

void TestCpuStepper::init()
{
    m_cpu = std::make_unique<FakeCpu>();
    m_control = std::make_unique<CpuControl>(*m_cpu);
    m_flash = {.range = {0x08000000, 0x400}, .data = std::vector<std::uint8_t>(0x400)};

    std::vector<LineRow> rows;
    const auto line = [&](std::uint32_t address, std::uint32_t number) {
        rows.push_back({address, {0, number}, true});
    };
    const auto end = [&](std::uint32_t address) { rows.push_back({.address = address}); };
    std::vector<FrameRow> frames;
    const auto function = [&](std::uint32_t begin, std::uint32_t size, bool savesLink) {
        frames.push_back({.address = begin, .isKnown = true, .startsFunction = true,
                          .baseRegister = 13});
        if (savesLink) {
            frames.push_back({.address = begin + 2, .isKnown = true, .baseRegister = 13,
                              .baseOffset = 4, .returnOffset = -4});
        }
        frames.push_back({.address = begin + size});
    };

    line(Main, 10);
    code(Main, {Nop});
    line(Main + 2, 11); // x = caller() + ...
    call(Main + 2, Caller);
    code(Main + 6, {Nop});
    line(Main + 8, 12);
    call(Main + 8, Library);
    line(Main + 12, 13); // a loop in one line
    code(Main + 12, {Decrement, ifNotZero(Main + 14, Main + 12)});
    line(Main + 16, 14);
    call(Main + 16, Jumper);
    code(Main + 20, {Nop});
    line(Main + 22, 15);
    call(Main + 22, Recursive);
    line(Main + 26, 16); // while (!isReady);
    code(Main + 26, {FakeCpu::CheckReady, ifNotZero(Main + 28, Main + 26)});
    line(Main + 30, 17);
    code(Main + 30, {FakeCpu::CallSupervisor});
    line(Main + 32, 18); // while (1);
    code(Main + 32, {always(Main + 32, Main + 32)});
    end(Main + 34);
    function(Main, 34, false);

    line(Caller, 30);
    code(Caller, {PushLink});
    line(Caller + 2, 31);
    call(Caller + 2, Leaf);
    line(Caller + 6, 32);
    code(Caller + 6, {PopReturn});
    end(Caller + 8);
    function(Caller, 8, true);

    line(Leaf, 40);
    code(Leaf, {Nop});
    line(Leaf + 2, 41);
    code(Leaf + 2, {Return});
    end(Leaf + 4);
    function(Leaf, 4, false);

    line(Jumper, 50);
    code(Jumper, {Nop});
    line(Jumper + 2, 51);
    call(Jumper + 2, Leaf, 0xB800); // jumps instead of a call, as its last action
    end(Jumper + 6);
    function(Jumper, 6, false);

    line(Handler, 60);
    code(Handler, {Nop});
    line(Handler + 2, 61);
    code(Handler + 2, {FakeCpu::SetReady});
    line(Handler + 4, 62);
    code(Handler + 4, {Return});
    end(Handler + 6);
    function(Handler, 6, false);
    m_cpu->handler = Handler;

    line(Recursive, 70);
    code(Recursive, {PushLink});
    line(Recursive + 2, 71);
    code(Recursive + 2, {Decrement, ifZero(Recursive + 4, Recursive + 10)});
    line(Recursive + 6, 72);
    call(Recursive + 6, Recursive);
    line(Recursive + 10, 73);
    code(Recursive + 10, {PopReturn});
    end(Recursive + 12);
    function(Recursive, 12, true);

    code(Library, {Nop, Nop, Return});

    m_symbols = std::make_shared<const ElfSymbols>(
        std::vector<TypeInfo>{{.name = "void"}}, std::vector<Variable>{},
        std::vector<std::string>{"a.c"}, rows, std::vector<MemoryRegion>{m_flash},
        std::vector<Function>{}, frames);
}

void TestCpuStepper::goesToTheNextLine()
{
    for (const StepKind kind : {StepKind::Over, StepKind::Into}) {
        m_cpu->place(Main);
        QCOMPARE(lineAfter(kind), 11);
        QCOMPARE(m_cpu->executed.size(), 1u);
    }
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
    QCOMPARE(m_control->read().state, CpuState::Paused);
}

void TestCpuStepper::stepsOverCalls()
{
    m_cpu->place(Main + 2);
    QCOMPARE(lineAfter(StepKind::Over), 12); // the rest of line 11, too
    QCOMPARE(m_cpu->executed[Leaf], 1);
    QCOMPARE(m_cpu->executed[Main + 6], 1);
    m_cpu->r0() = 1;
    QCOMPARE(lineAfter(StepKind::Over), 13);
    QCOMPARE(m_cpu->executed[Library + 4], 1);
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
}

void TestCpuStepper::stepsIntoCalls()
{
    m_cpu->place(Main + 2);
    QCOMPARE(lineAfter(StepKind::Into), 30);
    QCOMPARE(m_cpu->pc(), Caller);
    QCOMPARE(lineAfter(StepKind::Into), 31);
    QCOMPARE(lineAfter(StepKind::Into), 40);
    QCOMPARE(lineAfter(StepKind::Into), 41);
    QCOMPARE(lineAfter(StepKind::Into), 32); // back
    // A library without source code is executed as a whole.
    m_cpu->place(Main + 8);
    QCOMPARE(lineAfter(StepKind::Into), 13);
    QCOMPARE(m_cpu->executed[Library + 4], 1);
}

void TestCpuStepper::stepsOutOfFunctions()
{
    m_cpu->place(Main + 2);
    QCOMPARE(lineAfter(StepKind::Into), 30);
    QCOMPARE(lineAfter(StepKind::Into), 31); // the return address is on the stack now
    QCOMPARE(lineAfter(StepKind::Into), 40);
    QCOMPARE(lineAfter(StepKind::Out), 32); // from LR
    QCOMPARE(lineAfter(StepKind::Out), 11);
    QCOMPARE(m_cpu->pc(), Main + 6); // behind the call
    QCOMPARE(m_cpu->sp(), FakeCpu::StackTop);
}

void TestCpuStepper::completesTheLineOfTheCaller()
{
    m_cpu->place(Main + 2);
    QCOMPARE(lineAfter(StepKind::Into), 30);
    QCOMPARE(lineAfter(StepKind::Over), 31);
    QCOMPARE(lineAfter(StepKind::Over), 32);
    QCOMPARE(lineAfter(StepKind::Over), 12);
}

void TestCpuStepper::followsJumpsToFunctions()
{
    m_cpu->place(Main + 16);
    QCOMPARE(lineAfter(StepKind::Into), 50);
    QCOMPARE(lineAfter(StepKind::Into), 51);
    QCOMPARE(lineAfter(StepKind::Into), 40); // the function it jumps to
    m_cpu->place(Main + 16);
    QCOMPARE(lineAfter(StepKind::Into), 50);
    QCOMPARE(lineAfter(StepKind::Over), 51);
    QCOMPARE(lineAfter(StepKind::Over), 15);
}

void TestCpuStepper::stepsOverRecursion()
{
    m_cpu->place(Main + 22);
    m_cpu->r0() = 4;
    QCOMPARE(lineAfter(StepKind::Into), 70);
    QCOMPARE(lineAfter(StepKind::Over), 71);
    const std::uint32_t stack = m_cpu->sp();
    QCOMPARE(lineAfter(StepKind::Over), 72);
    QCOMPARE(lineAfter(StepKind::Over), 73); // of this call, not of an inner one
    QCOMPARE(m_cpu->sp(), stack);
    QCOMPARE(m_cpu->r0(), 0u);
}

void TestCpuStepper::stepsOutOfRecursion()
{
    m_cpu->place(Main + 22);
    m_cpu->r0() = 4;
    for (const int expected : {70, 71, 72, 70, 71, 72}) {
        QCOMPARE(lineAfter(StepKind::Into), expected);
    }
    const std::uint32_t stack = m_cpu->sp();
    QCOMPARE(lineAfter(StepKind::Out), 73);
    QCOMPARE(m_cpu->sp(), stack + 4);
}

void TestCpuStepper::endsInLoops()
{
    m_cpu->place(Main + 12);
    m_cpu->r0() = 20;
    QCOMPARE(lineAfter(StepKind::Over), 14);
    QCOMPARE(m_cpu->executed[Main + 12], 20);

    m_cpu->place(Main + 32); // endless
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(lineAfter(StepKind::Over), 18);
    QVERIFY(timer.elapsed() >= 400);
    QVERIFY(timer.elapsed() < 3000);
}

void TestCpuStepper::letsInterruptsRun()
{
    // Interrupts must not catch the step, but must not starve either.
    m_cpu->place(Main);
    m_cpu->pendingInterrupts = 2;
    QCOMPARE(lineAfter(StepKind::Over), 11);
    QCOMPARE(m_cpu->pendingInterrupts, 0);
    QCOMPARE(m_cpu->executed[Handler + 4], 2);

    // A line that waits for one.
    m_cpu->place(Main + 26);
    m_cpu->isReady = false;
    CpuStepper stepper(*m_cpu, *m_control, m_symbols, StepKind::Over);
    QCOMPARE(stepper.advance(std::chrono::milliseconds(5)).state, CpuStepper::State::Working);
    m_cpu->pendingInterrupts = 1;
    CpuStepper::Progress progress;
    for (int i = 0; i < 20 && progress.state == CpuStepper::State::Working; ++i) {
        progress = stepper.advance(std::chrono::milliseconds(5));
    }
    QCOMPARE(progress.state, CpuStepper::State::Done);
    QCOMPARE(line(), 17);
}

void TestCpuStepper::leavesInterrupts()
{
    // A breakpoint in the handler.
    const std::array<std::uint32_t, 1> places{Handler};
    m_cpu->place(Main);
    QVERIFY(m_control->setBreakpoints(places).done);
    m_cpu->pendingInterrupts = 1;
    QCOMPARE(lineAfter(StepKind::Over), 60);
    QVERIFY(m_control->setBreakpoints({}).done);
    QCOMPARE(lineAfter(StepKind::Over), 61);
    QCOMPARE(m_cpu->exception(), 44u);
    QCOMPARE(lineAfter(StepKind::Out), 10); // where it was interrupted
    QCOMPARE(m_cpu->pc(), Main);
    QCOMPARE(m_cpu->exception(), 0u);

    // Also by its last line.
    QVERIFY(m_control->setBreakpoints(places).done);
    m_cpu->pendingInterrupts = 1;
    QCOMPARE(lineAfter(StepKind::Over), 60);
    QVERIFY(m_control->setBreakpoints({}).done);
    QCOMPARE(lineAfter(StepKind::Over), 61);
    QCOMPARE(lineAfter(StepKind::Over), 62);
    QCOMPARE(lineAfter(StepKind::Over), 10);

    // A supervisor call is executed as a whole.
    m_cpu->place(Main + 30);
    QCOMPARE(lineAfter(StepKind::Into), 18);
    QCOMPARE(m_cpu->executed[Handler + 4], 1);
}

void TestCpuStepper::stopsAtBreakpoints()
{
    const std::array<std::uint32_t, 2> places{Leaf, Main + 2};
    m_cpu->place(Main);
    QVERIFY(m_control->setBreakpoints(places).done);
    QCOMPARE(lineAfter(StepKind::Over), 11); // it is at one now
    QCOMPARE(lineAfter(StepKind::Over), 40); // inside the called function
    QCOMPARE(m_cpu->breakpointsInUse(), 2);
    QCOMPARE(lineAfter(StepKind::Over), 41);
    QCOMPARE(lineAfter(StepKind::Out), 32);
    QCOMPARE(m_cpu->breakpointsInUse(), 2);
}

void TestCpuStepper::needsABreakpoint()
{
    m_cpu->breakpointCount = 1;
    const std::array<std::uint32_t, 1> places{Handler};
    m_cpu->place(Main);
    QVERIFY(m_control->setBreakpoints(places).done);
    QCOMPARE(lineAfter(StepKind::Over), 11); // nothing is called
    QCOMPARE(step(StepKind::Over).state, CpuStepper::State::NoBreakpoint);
    QCOMPARE(m_cpu->pc(), Main + 2); // and nothing happened
    QCOMPARE(m_cpu->breakpointsInUse(), 1);
    QVERIFY(!m_cpu->doInterruptsWait());
    QCOMPARE(lineAfter(StepKind::Into), 30);
    QCOMPARE(step(StepKind::Out).state, CpuStepper::State::NoBreakpoint);
    QCOMPARE(m_cpu->pc(), Caller);
}

void TestCpuStepper::knowsNoCaller()
{
    m_cpu->place(Library);
    QCOMPARE(step(StepKind::Out).state, CpuStepper::State::NoCaller);
    // After a reset, LR looks as in an interrupt.
    m_cpu->place(Main);
    QCOMPARE(step(StepKind::Out).state, CpuStepper::State::NoCaller);
    QCOMPARE(m_cpu->pc(), Main);
    m_cpu->place(Caller + 2); // the stack is empty
    QCOMPARE(step(StepKind::Out).state, CpuStepper::State::NoCaller);
    QCOMPARE(m_cpu->pc(), Caller + 2);
}

void TestCpuStepper::canBeCancelled()
{
    m_cpu->place(Main + 22);
    m_cpu->r0() = 1'000'000'000; // it takes long
    CpuStepper stepper(*m_cpu, *m_control, m_symbols, StepKind::Over);
    QCOMPARE(stepper.advance(std::chrono::milliseconds(30)).state, CpuStepper::State::Working);
    QVERIFY(m_control->pause().done);
    QCOMPARE(stepper.cancel(), ProbeStatus::Ok);
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
    QVERIFY(!m_cpu->doInterruptsWait());
    QVERIFY(m_control->isHeld());
}

void TestCpuStepper::survivesLostLink()
{
    m_cpu->place(Main);
    m_cpu->isBroken = true;
    const CpuStepper::Progress progress = step(StepKind::Over);
    QCOMPARE(progress.state, CpuStepper::State::Failed);
    QCOMPARE(progress.status, ProbeStatus::LinkLost);
}

void TestCpuStepper::stepsSingleInstructions()
{
    m_cpu->place(Main);
    const auto stepTo = [this](StepKind kind) {
        return step(kind).state == CpuStepper::State::Done ? m_cpu->pc() : 0;
    };
    QCOMPARE(stepTo(StepKind::OverInstruction), Main + 2);
    QCOMPARE(stepTo(StepKind::OverInstruction), Main + 6); // the call as a whole
    QCOMPARE(m_cpu->executed[Leaf], 1);
    QCOMPARE(stepTo(StepKind::IntoInstruction), Main + 8);
    // Also in a library without source code, and back.
    QCOMPARE(stepTo(StepKind::IntoInstruction), Library);
    QCOMPARE(stepTo(StepKind::IntoInstruction), Library + 2);
    QCOMPARE(stepTo(StepKind::IntoInstruction), Library + 4);
    QCOMPARE(stepTo(StepKind::IntoInstruction), Main + 12);
    QCOMPARE(m_cpu->breakpointsInUse(), 0);
    QVERIFY(!m_cpu->doInterruptsWait());
    // One round of a loop, and an interrupt does not catch the step.
    m_cpu->place(Main + 32);
    m_cpu->pendingInterrupts = 1;
    QCOMPARE(stepTo(StepKind::IntoInstruction), Main + 32);
    QCOMPARE(m_cpu->pendingInterrupts, 0);
}

void TestCpuStepper::readsRegisters()
{
    m_cpu->place(Main + 2);
    m_cpu->r0() = 0x1234;
    CpuControl::AllRegisters registers = m_control->readRegisters(false);
    QCOMPARE(registers.status, ProbeStatus::Ok);
    QVERIFY(registers.values);
    QCOMPARE(registers.values->general[0], 0x1234u);
    QCOMPARE(registers.values->general[13], FakeCpu::StackTop);
    QCOMPARE(registers.values->general[15], Main + 2);
    QCOMPARE(registers.values->mainStack, FakeCpu::StackTop);
    QVERIFY(registers.values->floats.empty());
    QVERIFY(m_control->readRegisters(true).values->floats.empty()); // it has none
    m_cpu->hasFloats = true;
    registers = m_control->readRegisters(true);
    QCOMPARE(registers.values->floats.size(), 33u);
    QCOMPARE(registers.values->floats[2], 0x40000000u); // 2.0

    m_cpu->place(Main + 32);
    QVERIFY(m_control->start().done);
    registers = m_control->readRegisters(false);
    QCOMPARE(registers.status, ProbeStatus::Ok);
    QVERIFY(!registers.values); // it runs
    m_cpu->isBroken = true;
    QCOMPARE(m_control->readRegisters(false).status, ProbeStatus::LinkLost);
}

void TestCpuStepper::readsFramesOfPrograms()
{
    // -Og code of two compilers with DWARF 5 and 4.
    for (const char *name : {"/sample.elf", "/sample_dwarf4.elf", "/sample_cpp.elf"}) {
        const ElfParseResult result
            = ElfSymbolParser::parse(std::string(COLDHEX_FIXTURE_DIR) + name);
        QVERIFY(result.symbols);
        int starts = 0;
        for (const MemoryRegion &region : result.symbols->memoryRegions()) {
            for (std::uint32_t i = 0; i < region.range.size; i += 2) {
                const std::uint32_t address = region.range.address + i;
                if (!result.symbols->isFunctionStart(address)) {
                    continue;
                }
                ++starts;
                // Nothing is saved yet at the start of a function.
                const FrameRow *row = result.symbols->frameOf(address);
                QCOMPARE(row->baseRegister, 13u);
                QCOMPARE(row->baseOffset, 0);
                QVERIFY(!row->returnOffset);
            }
        }
        QVERIFY2(starts > 0, name);
        QVERIFY(!result.symbols->frameOf(0x10000000));
    }
}

QTEST_APPLESS_MAIN(TestCpuStepper)
#include "test_cpu_stepper.moc"
