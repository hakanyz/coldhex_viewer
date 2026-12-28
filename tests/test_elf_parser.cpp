#include "core/ElfSymbolParser.h"

#include <QtTest>

namespace {

const QString FixtureDir = QStringLiteral(COLDHEX_FIXTURE_DIR "/");

std::filesystem::path toPath(const QString &path)
{
    return path.toStdU16String();
}

QByteArray fixtureBytes(const QString &name)
{
    QFile file(FixtureDir + name);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// The child with this name, or an empty node.
VariableNode childNamed(const ElfSymbols &symbols, const VariableNode &node, const char *name)
{
    for (std::uint32_t i = 0; i < symbols.childCount(node); ++i) {
        if (VariableNode child = symbols.child(node, i); child.name == name) {
            return child;
        }
    }
    return {};
}

} // namespace

class TestElfParser : public QObject
{
    Q_OBJECT

private slots:
    void tellsCharactersFromBytes();
    // Every test of sample.c runs on the output of a current and of an old
    // compiler, because they describe the same program differently.
    void baseTypes_data();
    void baseTypes();
    void staticVariables_data() { sampleFiles(); }
    void staticVariables();
    void structMembers_data() { sampleFiles(); }
    void structMembers();
    void bitFields_data() { sampleFiles(); }
    void bitFields();
    void enumValues_data() { sampleFiles(); }
    void enumValues();
    void arrays_data() { sampleFiles(); }
    void arrays();
    void pointers_data() { sampleFiles(); }
    void pointers();
    void functions_data() { sampleFiles(); }
    void functions();
    void functionsOfClasses();
    void lineLookup_data() { sampleFiles(); }
    void lineLookup();
    void breakpointLookup_data() { sampleFiles(); }
    void breakpointLookup();

    void cppScopes();
    void cppInheritance();
    void constantsAreNotWritable();
    void discardedCodeIsIgnored();
    void flashContentUsesLoadAddress();

    void reportsFileErrors();
    void acceptsUnicodePathAndReleasesFile();

private:
    void sampleFiles();
    void load(const QString &path);
    ElfParseResult parseBytes(const QByteArray &bytes);

    std::shared_ptr<const ElfSymbols> m_symbols;
};

void TestElfParser::sampleFiles()
{
    QTest::addColumn<QString>("file");
    QTest::newRow("DWARF 5") << "sample.elf";
    QTest::newRow("DWARF 4") << "sample_dwarf4.elf";
}

void TestElfParser::load(const QString &name)
{
    const ElfParseResult result = ElfSymbolParser::parse(toPath(FixtureDir + name));
    m_symbols = result.symbols;
    QVERIFY2(result.symbols, result.detail.c_str());
    QCOMPARE(result.error, ElfError::None);
}

ElfParseResult TestElfParser::parseBytes(const QByteArray &bytes)
{
    QTemporaryFile file;
    if (!file.open() || file.write(bytes) != bytes.size()) {
        return {};
    }
    file.close();
    return ElfSymbolParser::parse(toPath(file.fileName()));
}

void TestElfParser::baseTypes_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QString>("name");
    QTest::addColumn<quint32>("address");
    QTest::addColumn<quint32>("size");
    QTest::addColumn<TypeKind>("kind");
    QTest::addColumn<QString>("typeName");

    for (const char *file : {"sample.elf", "sample_dwarf4.elf"}) {
        const auto row = [&](const char *name, quint32 address, quint32 size, TypeKind kind,
                             const char *typeName) {
            QTest::addRow("%s %s", file, name)
                << file << name << address << size << kind << typeName;
        };
        row("g_u8", 0x20000008, 1, TypeKind::UnsignedInt, "uint8_t");
        row("g_i32", 0x2000000C, 4, TypeKind::SignedInt, "int32_t");
        row("g_float", 0x20000010, 4, TypeKind::Float, "float");
        row("g_double", 0x20000040, 8, TypeKind::Float, "double");
        row("g_zero", 0x20000048, 4, TypeKind::UnsignedInt, "uint32_t");
    }
}

void TestElfParser::baseTypes()
{
    QFETCH(QString, file);
    QFETCH(QString, name);
    QFETCH(quint32, address);
    QFETCH(quint32, size);
    QFETCH(TypeKind, kind);
    QFETCH(QString, typeName);

    load(file);
    QVERIFY(m_symbols);
    const Variable *variable = m_symbols->findVariable(name.toStdString());
    QVERIFY(variable);
    QCOMPARE(variable->node.address, address);
    QCOMPARE(variable->file, "sample.c");
    QVERIFY(variable->function.empty());
    QVERIFY(variable->writable);

    const TypeInfo &type = m_symbols->type(variable->node.type);
    QCOMPARE(type.size, size);
    QCOMPARE(type.kind, kind);
    QCOMPARE(QString::fromStdString(type.name), typeName);
    QCOMPARE(m_symbols->childCount(variable->node), 0u);
}

void TestElfParser::staticVariables()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const Variable *fileStatic = m_symbols->findVariable("s_file_counter");
    QVERIFY(fileStatic);
    QCOMPARE(fileStatic->node.address, 0x20000004u);
    QVERIFY(fileStatic->function.empty());

    const Variable *localStatic = m_symbols->findVariable("s_local_counter");
    QVERIFY(localStatic);
    QCOMPARE(localStatic->node.address, 0x20000000u);
    QCOMPARE(localStatic->function, "update");

    // Parameters and other stack variables have no fixed address.
    QVERIFY(!m_symbols->findVariable("step"));
    QCOMPARE(m_symbols->variables().size(), 10u);
}

void TestElfParser::structMembers()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const Variable *sensor = m_symbols->findVariable("g_sensor");
    QVERIFY(sensor);
    QCOMPARE(sensor->node.address, 0x20000018u);
    const TypeInfo &type = m_symbols->type(sensor->node.type);
    QCOMPARE(type.kind, TypeKind::Struct);
    QCOMPARE(type.name, "Sensor");
    QCOMPARE(type.size, 28u);
    QCOMPARE(m_symbols->childCount(sensor->node), 7u);

    // After `id` come three padding bytes.
    const VariableNode position = childNamed(*m_symbols, sensor->node, "position");
    QCOMPARE(position.address, 0x20000018u + 4);
    QCOMPARE(m_symbols->type(position.type).name, "Point");
    QCOMPARE(childNamed(*m_symbols, position, "y").address, 0x20000018u + 8);

    const VariableNode status = childNamed(*m_symbols, sensor->node, "status");
    QCOMPARE(status.address, 0x20000018u + 20);
    QCOMPARE(m_symbols->type(status.type).kind, TypeKind::Union);
    QCOMPARE(childNamed(*m_symbols, status, "raw").address, status.address);
    const VariableNode bytes = childNamed(*m_symbols, status, "bytes");
    QCOMPARE(m_symbols->child(bytes, 3).address, status.address + 3);
}

void TestElfParser::bitFields()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    // `mode` takes one byte (offset 24), the bit fields follow in the next one.
    const Variable *sensor = m_symbols->findVariable("g_sensor");
    QVERIFY(sensor);
    const VariableNode ready = childNamed(*m_symbols, sensor->node, "ready");
    QCOMPARE(ready.address, 0x20000018u + 25);
    QCOMPARE(int(ready.bitOffset), 0);
    QCOMPARE(int(ready.bitSize), 1);

    const VariableNode channel = childNamed(*m_symbols, sensor->node, "channel");
    QCOMPARE(channel.address, 0x20000018u + 25);
    QCOMPARE(int(channel.bitOffset), 1);
    QCOMPARE(int(channel.bitSize), 5);
}

void TestElfParser::enumValues()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const Variable *sensor = m_symbols->findVariable("g_sensor");
    QVERIFY(sensor);
    const VariableNode mode = childNamed(*m_symbols, sensor->node, "mode");
    const TypeInfo &type = m_symbols->type(mode.type);
    QCOMPARE(type.kind, TypeKind::Enum);
    QCOMPARE(type.name, "Mode");
    QCOMPARE(type.size, 1u);
    QCOMPARE(type.enumerators.size(), 3u);
    QCOMPARE(type.enumerators[2].name, "MODE_FAULT");
    QCOMPARE(type.enumerators[2].value, 10);
}

void TestElfParser::arrays()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const Variable *matrix = m_symbols->findVariable("g_matrix");
    QVERIFY(matrix);
    const TypeInfo &type = m_symbols->type(matrix->node.type);
    QCOMPARE(type.name, "uint16_t[2][3]");
    QCOMPARE(type.size, 12u);
    QCOMPARE(m_symbols->childCount(matrix->node), 2u);

    const VariableNode row = m_symbols->child(matrix->node, 1);
    QCOMPARE(row.name, "[1]");
    QCOMPARE(m_symbols->type(row.type).name, "uint16_t[3]");
    QCOMPARE(m_symbols->childCount(row), 3u);

    const VariableNode element = m_symbols->child(row, 2);
    QCOMPARE(element.address, 0x20000034u + 5 * 2);
    QCOMPARE(m_symbols->type(element.type).kind, TypeKind::UnsignedInt);
}

void TestElfParser::pointers()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const Variable *pointer = m_symbols->findVariable("g_sensor_ptr");
    QVERIFY(pointer);
    const TypeInfo &type = m_symbols->type(pointer->node.type);
    QCOMPARE(type.kind, TypeKind::Pointer);
    QCOMPARE(type.name, "Sensor *");
    QCOMPARE(type.size, 4u);
    QCOMPARE(m_symbols->childCount(pointer->node), 0u);
}

void TestElfParser::functions()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);
    const std::vector<Function> &functions = m_symbols->functions();
    QCOMPARE(functions.size(), 2u);
    QCOMPARE(functions[0].name, "update");
    QCOMPARE(functions[0].location, (SourceLocation{0, 49}));
    QCOMPARE(functions[1].name, "Reset_Handler");
    QCOMPARE(functions[1].location, (SourceLocation{0, 58}));
}

void TestElfParser::functionsOfClasses()
{
    load("sample_cpp.elf");
    QVERIFY(m_symbols);
    std::vector<std::string> names;
    for (const Function &function : m_symbols->functions()) {
        names.push_back(function.name);
    }
    // Not discardedFunction().
    QCOMPARE(names, (std::vector<std::string>{"app::Motor::start", "Reset_Handler"}));
}

void TestElfParser::lineLookup()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);
    QCOMPARE(m_symbols->sourceFiles(), std::vector<std::string>{"sample.c"});

    // Several lines can share an address; the last one is where the code is.
    QCOMPARE(m_symbols->locationOf(0x08000000), (SourceLocation{0, 53}));
    // An address between two rows belongs to the first one.
    QCOMPARE(m_symbols->locationOf(0x0800000A), (SourceLocation{0, 54}));
    QCOMPARE(m_symbols->locationOf(0x08000018), (SourceLocation{0, 59}));

    QCOMPARE(m_symbols->locationOf(0x07FFFFFE), std::nullopt);
    QCOMPARE(m_symbols->locationOf(0x08000058), std::nullopt); // first byte after the code
}

void TestElfParser::breakpointLookup()
{
    QFETCH(QString, file);
    load(file);
    QVERIFY(m_symbols);

    const auto exact = m_symbols->breakpointFor({0, 62});
    QVERIFY(exact);
    QCOMPARE(exact->address, 0x08000024u);
    QCOMPARE(exact->location.line, 62u);

    // Line 52 is empty: the breakpoint moves to the next line with code.
    const auto moved = m_symbols->breakpointFor({0, 52});
    QVERIFY(moved);
    QCOMPARE(moved->location.line, 53u);
    QCOMPARE(moved->address, 0x08000000u);

    QVERIFY(!m_symbols->breakpointFor({0, 1000}));
    QVERIFY(!m_symbols->breakpointFor({1, 1})); // no such file
}

void TestElfParser::cppScopes()
{
    load("sample_cpp.elf");
    QVERIFY(m_symbols);

    const Variable *level = m_symbols->findVariable("app::detail::g_level");
    QVERIFY(level);
    QCOMPARE(level->node.address, 0x20000000u);

    const Variable *count = m_symbols->findVariable("app::Motor::s_count");
    QVERIFY(count);
    QCOMPARE(count->node.address, 0x20000004u);
    QCOMPARE(m_symbols->type(count->node.type).name, "uint32_t");

    const Variable *starts = m_symbols->findVariable("s_starts");
    QVERIFY(starts);
    QCOMPARE(starts->function, "start");
}

void TestElfParser::cppInheritance()
{
    load("sample_cpp.elf");
    QVERIFY(m_symbols);

    const Variable *motor = m_symbols->findVariable("app::g_motor");
    QVERIFY(motor);
    QCOMPARE(m_symbols->type(motor->node.type).kind, TypeKind::Struct);
    // The base class and two members. The static member is not in the object.
    QCOMPARE(m_symbols->childCount(motor->node), 3u);

    const VariableNode base = childNamed(*m_symbols, motor->node, "Base");
    QCOMPARE(childNamed(*m_symbols, base, "id").address, motor->node.address);
    QCOMPARE(childNamed(*m_symbols, motor->node, "speed").address, motor->node.address + 4);

    const VariableNode next = childNamed(*m_symbols, motor->node, "next");
    QCOMPARE(m_symbols->type(next.type).name, "Motor *");
}

void TestElfParser::constantsAreNotWritable()
{
    load("sample_cpp.elf");
    QVERIFY(m_symbols);

    const Variable *table = m_symbols->findVariable("g_table");
    QVERIFY(table);
    QVERIFY(!table->writable);
    QCOMPARE(m_symbols->childCount(table->node), 3u);
}

void TestElfParser::discardedCodeIsIgnored()
{
    load("sample_cpp.elf");
    QVERIFY(m_symbols);

    QVERIFY(!m_symbols->findVariable("g_discarded"));
    QVERIFY(!m_symbols->locationOf(0));
    QVERIFY(!m_symbols->locationOf(2));
}

void TestElfParser::flashContentUsesLoadAddress()
{
    // The sample is linked to run its variables without a copy in Flash.
    QByteArray bytes = fixtureBytes("sample.elf");
    const auto code = flashContent(parseBytes(bytes).symbols->memoryRegions());
    QCOMPARE(code.size(), 1u);
    QCOMPARE(code[0].range, (MemoryRange{0x08000000, 0x58}));

    // p_paddr of the second program header: right behind the code, as usual.
    const qsizetype field = 52 + 32 + 12;
    bytes.replace(field, 4, QByteArray("\x58\x00\x00\x08", 4));
    const auto all = flashContent(parseBytes(bytes).symbols->memoryRegions());
    QCOMPARE(all.size(), 2u);
    QCOMPARE(all[1].range, (MemoryRange{0x08000058, 0x48}));
    QCOMPARE(all[1].data.size(), 0x48u);
    QCOMPARE(all[1].data[8], 0x12); // g_u8
}

void TestElfParser::reportsFileErrors()
{
    QCOMPARE(ElfSymbolParser::parse(toPath(FixtureDir + "missing.elf")).error,
             ElfError::CannotOpen);
    QCOMPARE(parseBytes({}).error, ElfError::NotElf);
    QCOMPARE(parseBytes(QByteArray(1000, 'x')).error, ElfError::NotElf);

    const QByteArray original = fixtureBytes("sample.elf");
    QVERIFY(!original.isEmpty());

    QByteArray otherMachine = original;
    otherMachine[18] = 62; // x86-64
    QCOMPARE(parseBytes(otherMachine).error, ElfError::Unsupported);

    QByteArray withoutDebugInfo = original;
    withoutDebugInfo.replace(".debug_", ".other_");
    QCOMPARE(parseBytes(withoutDebugInfo).error, ElfError::NoDebugInfo);

    // A file the linker has not finished writing.
    QCOMPARE(parseBytes(original.left(original.size() / 2)).error, ElfError::Corrupt);
}

void TestElfParser::acceptsUnicodePathAndReleasesFile()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("\u00f6\u015f\u6e2c.elf"));
    QVERIFY(QFile::copy(FixtureDir + "sample.elf", path));

    QVERIFY(ElfSymbolParser::parse(toPath(path)).symbols);
    // Windows refuses to delete a file that is still open.
    QVERIFY(QFile::remove(path));
}

void TestElfParser::tellsCharactersFromBytes()
{
    const auto symbols = ElfSymbolParser::parse(COLDHEX_FIXTURE_DIR "/sample_text.elf").symbols;
    QVERIFY(symbols);
    const auto isCharacter = [&](const char *path) {
        const auto node = symbols->findPath(path);
        return node && symbols->type(node->type).isCharacter;
    };
    QVERIFY(isCharacter("g_letter"));
    QVERIFY(isCharacter("g_text[0]"));
    QVERIFY(isCharacter("g_version[0]"));
    QVERIFY(isCharacter("g_device.name[1]"));
    QVERIFY(!isCharacter("g_text"));
    QVERIFY(!isCharacter("g_bytes[0]"));
    QVERIFY(!isCharacter("g_signed[0]"));
}

QTEST_GUILESS_MAIN(TestElfParser)
#include "test_elf_parser.moc"
