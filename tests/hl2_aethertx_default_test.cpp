// RFC #7524 option 2 (HL2 mini): the HL2 has no voice processing of its own, so
// with nothing stored its voice goes through AetherTX's compressor. Pinned here:
// the policy table, the HL2's declaration (and that ANAN, also host-modulated,
// declares none, nor does any other backend), that the default is applied in
// memory and never stored, that any stored choice wins on every radio, that PROC
// switched off on the HL2 survives a restart under its own key and never
// rewrites the strip's ClientCompTxEnabled, that the default is published to
// PROC without being a PROC command, and the compressor values the default runs
// with. Isolated settings, no audio device, no radio, no socket.

#include "TestSettingsProfile.h"
#include "core/AppSettings.h"
#include "core/AudioEngine.h"
#include "core/ClientComp.h"
#include "core/ClientEq.h"
#include "core/HostVoiceChainPolicy.h"
#include "core/SettingsPaths.h"
#include "core/backends/anan/AnanBackend.h"
#include "core/backends/flex/FlexBackend.h"
#include "core/backends/hl2/Hl2Backend.h"
#include "core/backends/icom/IcomCivBackend.h"
#include "core/backends/sim/SimBackend.h"
#ifdef AETHER_BACKEND_RTL
#include "core/backends/rtl/RtlSdrBackend.h"
#endif
#include "models/TransmitModel.h"

#include <QFile>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

using namespace AetherSDR;
using Choice = StoredTxCompressorChoice;

namespace {
constexpr auto kKey = "ClientCompTxEnabled";
constexpr auto kProcOffKey = "HostTxProcCompressorOff";

void clearStored()
{
    AppSettings::instance().remove(kKey);
    AppSettings::instance().remove(kProcOffKey);
    AppSettings::instance().remove("ClientCompTxRatio");
    AppSettings::instance().save();
}

QString readSource(const char* relative)
{
    QFile f(QStringLiteral(AETHER_SOURCE_DIR "/") + QLatin1String(relative));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(f.readAll());
}

// The connect statement around `from`, up to the `});` closing its lambda;
// empty when `from` is not inside one.
QString connectStatementAt(const QString& src, qsizetype from)
{
    const qsizetype start = src.lastIndexOf(QStringLiteral("connect("), from);
    const qsizetype end = src.indexOf(QStringLiteral("});"), from);
    if (start < 0 || end < 0) return {};
    // `from` must lie inside that connect, not after an earlier one closed.
    if (src.mid(start, from - start).contains(QStringLiteral("});"))) return {};
    return src.mid(start, end - start);
}

void store(const char* value)
{
    AppSettings::instance().setValue(kKey, value);
    AppSettings::instance().save();
}

bool hl2WantsCompressor()
{
    const auto record = hl2::Hl2Backend().capabilities().hostTxVoiceDefault;
    return record.has_value() && record->compressor;
}
}  // namespace

class Hl2AetherTxDefaultTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void policyTable();
    void edgeTable();
    void theHl2DeclaresItAndAnanDoesNot();
    void everyOtherBackendDeclaresNone();
    void aFreshInstallOnAnHl2GetsTheCompressorOnUnstored();
    void anotherRadioAfterwardsGetsAetherTxsOwnDefault();
    void aStoredOffStaysOffOnTheHl2();
    void aStoredOnStaysOnOnAnotherRadio();
    void procOffOnTheHl2SurvivesARestartAndProcOnClearsIt();
    void procOffThenOnNeverRewritesTheStripChoice();
    void aStripStoreSupersedesProcOff();
    void aStoredOnSwitchedOffInMemoryStaysOff();
    void nothingUnderBypass();
    void thePublishedDefaultIsNotAProcCommand();
    void onlyTheOperatorsProcCommandStores();
    void theDefaultHookRunsOnTheGuiThread();
    void theDefaultRunsProcNorAndAnotherRadioGetsItsValuesBack();
};

void Hl2AetherTxDefaultTest::initTestCase()
{
    const QString isolatedDir = qEnvironmentVariable("AETHER_SETTINGS_DIR");
    QVERIFY(!isolatedDir.isEmpty());
    QCOMPARE(SettingsPaths::configDir(), isolatedDir);
    QVERIFY(QStandardPaths::isTestModeEnabled());
}

void Hl2AetherTxDefaultTest::policyTable()
{
    for (const bool procOff : {false, true}) {
        // PROC's Off counts only on a radio that relies on the compressor.
        QCOMPARE(hostTxCompressorOn(Choice::None, procOff, false), false);
        QCOMPARE(hostTxCompressorOn(Choice::Off, procOff, false), false);
        QCOMPARE(hostTxCompressorOn(Choice::On, procOff, false), true);
    }
    QCOMPARE(hostTxCompressorOn(Choice::None, false, true), true);
    QCOMPARE(hostTxCompressorOn(Choice::Off, false, true), false);
    QCOMPARE(hostTxCompressorOn(Choice::On, false, true), true);
    QCOMPARE(hostTxCompressorOn(Choice::None, true, true), false);
    QCOMPARE(hostTxCompressorOn(Choice::On, true, true), false);
}

void Hl2AetherTxDefaultTest::edgeTable()
{
    QVERIFY(hostTxVoiceDefaultEdge(true, std::nullopt, true));    // the connect edge
    QVERIFY(hostTxVoiceDefaultEdge(true, std::nullopt, false));
    QVERIFY(!hostTxVoiceDefaultEdge(true, true, true));           // a span change mid-session
    QVERIFY(hostTxVoiceDefaultEdge(true, false, true));           // the record itself changed
    QVERIFY(!hostTxVoiceDefaultEdge(false, std::nullopt, true));
}

void Hl2AetherTxDefaultTest::theHl2DeclaresItAndAnanDoesNot()
{
    QVERIFY(hl2WantsCompressor());
    // ANAN is host-modulated too, and keeps AetherTX's own default.
    QVERIFY(anan::AnanBackend().capabilities().hostModulates);
    QVERIFY(!anan::AnanBackend().capabilities().hostTxVoiceDefault.has_value());
}

void Hl2AetherTxDefaultTest::everyOtherBackendDeclaresNone()
{
    QVERIFY(!FlexBackend().capabilities().hostTxVoiceDefault.has_value());
    QVERIFY(!SimBackend().capabilities().hostTxVoiceDefault.has_value());
    QVERIFY(!icom::IcomCivBackend().capabilities().hostTxVoiceDefault.has_value());
#ifdef AETHER_BACKEND_RTL
    QVERIFY(!rtl::RtlSdrBackend().capabilities().hostTxVoiceDefault.has_value());
#endif
}

void Hl2AetherTxDefaultTest::aFreshInstallOnAnHl2GetsTheCompressorOnUnstored()
{
    clearStored();
    AudioEngine engine;
    QVERIFY(!engine.clientCompTx()->isEnabled());   // AetherTX's default, before a radio
    QVERIFY(engine.applyHostTxVoiceDefault(hl2WantsCompressor()));
    QVERIFY(engine.clientCompTx()->isEnabled());
    QVERIFY(!AppSettings::instance().contains(kKey));
    QVERIFY(!engine.applyHostTxVoiceDefault(hl2WantsCompressor()));   // a second edge: nothing
}

void Hl2AetherTxDefaultTest::anotherRadioAfterwardsGetsAetherTxsOwnDefault()
{
    clearStored();
    AudioEngine engine;
    engine.applyHostTxVoiceDefault(true);
    QVERIFY(engine.applyHostTxVoiceDefault(false));
    QVERIFY(!engine.clientCompTx()->isEnabled());
    QVERIFY(!AppSettings::instance().contains(kKey));
}

void Hl2AetherTxDefaultTest::aStoredOffStaysOffOnTheHl2()
{
    store("False");
    AudioEngine engine;
    QVERIFY(!engine.applyHostTxVoiceDefault(true));
    QVERIFY(!engine.clientCompTx()->isEnabled());
    QCOMPARE(AppSettings::instance().value(kKey).toString(), QStringLiteral("False"));
    clearStored();
}

void Hl2AetherTxDefaultTest::aStoredOnStaysOnOnAnotherRadio()
{
    store("True");
    AudioEngine engine;
    QVERIFY(engine.clientCompTx()->isEnabled());
    QVERIFY(!engine.applyHostTxVoiceDefault(false));
    QVERIFY(engine.clientCompTx()->isEnabled());
    clearStored();
}

void Hl2AetherTxDefaultTest::procOffOnTheHl2SurvivesARestartAndProcOnClearsIt()
{
    clearStored();
    {
        AudioEngine engine;
        engine.applyHostTxVoiceDefault(true);
        engine.clientCompTx()->setEnabled(false);   // what PROC off does
        engine.storeHostTxCompressorProcChoice(false);
        QVERIFY(!AppSettings::instance().contains(kKey));   // never the strip's key
    }
    {
        AudioEngine restarted;
        restarted.applyHostTxVoiceDefault(true);
        QVERIFY(!restarted.clientCompTx()->isEnabled());
        restarted.clientCompTx()->setEnabled(true);   // PROC on again
        restarted.storeHostTxCompressorProcChoice(true);
        QVERIFY(!AppSettings::instance().contains(kProcOffKey));
        QVERIFY(!AppSettings::instance().contains(kKey));
    }
    {
        AudioEngine again;
        again.applyHostTxVoiceDefault(true);
        QVERIFY(again.clientCompTx()->isEnabled());
    }
    // PROC's Off does not follow the operator to another radio.
    store("True");
    AppSettings::instance().setValue(kProcOffKey, "True");
    AppSettings::instance().save();
    {
        AudioEngine flex;
        QVERIFY(!flex.applyHostTxVoiceDefault(false));
        QVERIFY(flex.clientCompTx()->isEnabled());
    }
    clearStored();
}

// Review 2(a): a strip-stored "True" survives PROC off then on on the HL2, on
// both radios after a restart, with the strip's values.
void Hl2AetherTxDefaultTest::procOffThenOnNeverRewritesTheStripChoice()
{
    clearStored();
    store("True");
    AppSettings::instance().setValue("ClientCompTxRatio", "4");
    AppSettings::instance().save();
    {
        AudioEngine engine;
        QVERIFY(!engine.applyHostTxVoiceDefault(true));   // the stored choice applies
        engine.clientCompTx()->setEnabled(false);          // PROC off
        engine.storeHostTxCompressorProcChoice(false);
        engine.clientCompTx()->setEnabled(true);           // PROC on
        engine.storeHostTxCompressorProcChoice(true);
    }
    QCOMPARE(AppSettings::instance().value(kKey).toString(), QStringLiteral("True"));
    QVERIFY(!AppSettings::instance().contains(kProcOffKey));
    {
        AudioEngine flex;
        flex.applyHostTxVoiceDefault(false);
        QVERIFY(flex.clientCompTx()->isEnabled());
        QCOMPARE(flex.clientCompTx()->ratio(), 4.0f);
    }
    {
        AudioEngine hl2;
        hl2.applyHostTxVoiceDefault(true);
        QVERIFY(hl2.clientCompTx()->isEnabled());
        QCOMPARE(hl2.clientCompTx()->ratio(), 4.0f);   // not NOR over the stored ratio
    }
    clearStored();
}

void Hl2AetherTxDefaultTest::aStripStoreSupersedesProcOff()
{
    clearStored();
    AppSettings::instance().setValue(kProcOffKey, "True");
    {
        AudioEngine engine;
        engine.applyHostTxVoiceDefault(true);
        QVERIFY(!engine.clientCompTx()->isEnabled());
        engine.clientCompTx()->setEnabled(true);   // the strip's Compressor on
        engine.saveClientCompSettings();
    }
    QVERIFY(!AppSettings::instance().contains(kProcOffKey));
    AudioEngine restarted;
    restarted.applyHostTxVoiceDefault(true);
    QVERIFY(restarted.clientCompTx()->isEnabled());
    clearStored();
}

// Stored On, switched off in memory since (the HL2-to-Flex unwind): an edge
// leaves it off and writes no NOR over the stored values.
void Hl2AetherTxDefaultTest::aStoredOnSwitchedOffInMemoryStaysOff()
{
    clearStored();
    store("True");
    AppSettings::instance().setValue("ClientCompTxRatio", "4");
    AudioEngine engine;
    engine.clientCompTx()->setEnabled(false);
    QVERIFY(!engine.applyHostTxVoiceDefault(true));
    QVERIFY(!engine.clientCompTx()->isEnabled());
    QCOMPARE(engine.clientCompTx()->ratio(), 4.0f);
    clearStored();
}

void Hl2AetherTxDefaultTest::nothingUnderBypass()
{
    clearStored();
    AudioEngine engine;
    engine.setTxBypassed(true);   // every stage off: stores nothing
    QVERIFY(!AppSettings::instance().contains(kKey));
    QVERIFY(!engine.applyHostTxVoiceDefault(true));
    QVERIFY(!engine.clientCompTx()->isEnabled());
    clearStored();
}

// Review 2(b): the default is published to PROC with applySpeechProcessorState,
// which is not a PROC command, so it can never reach the store.
void Hl2AetherTxDefaultTest::thePublishedDefaultIsNotAProcCommand()
{
    TransmitModel tx;
    QSignalSpy commands(&tx, &TransmitModel::speechProcessorCommandIssued);
    QSignalSpy state(&tx, &TransmitModel::micStateChanged);
    QVERIFY(tx.applySpeechProcessorState(true, 0));
    QVERIFY(tx.speechProcessorEnable());
    QCOMPARE(tx.speechProcessorLevel(), 0);
    QCOMPARE(state.count(), 1);
    QCOMPARE(commands.count(), 0);
}

// Review 2(b): MainWindow cannot be built here, so its source is read. The PROC
// choice is stored once, in the speechProcessorCommandIssued slot, not in
// applySpeechProcessorToClientComp, which the connect re-push also calls.
void Hl2AetherTxDefaultTest::onlyTheOperatorsProcCommandStores()
{
    const QString src = readSource("src/gui/MainWindow_DspApplets.cpp");
    QVERIFY(!src.isEmpty());
    const QString call = QStringLiteral("storeHostTxCompressorProcChoice(");
    QCOMPARE(src.count(call), 1);
    const QString statement = connectStatementAt(src, src.indexOf(call));
    QVERIFY2(statement.contains(QStringLiteral("&TransmitModel::speechProcessorCommandIssued")),
             qPrintable(statement));
    for (const char* other : {"src/gui/MainWindow_Session.cpp", "src/gui/MainWindow.cpp"})
        QVERIFY(!readSource(other).contains(call));
}

// Review 1: the hook refreshes a widget, so its context object is `this` (the
// GUI thread), never m_audio (the audio thread).
void Hl2AetherTxDefaultTest::theDefaultHookRunsOnTheGuiThread()
{
    for (const char* file : {"src/gui/MainWindow_DspApplets.cpp",
                             "src/gui/MainWindow_Session.cpp"}) {
        const QString src = readSource(file);
        QVERIFY(!src.isEmpty());
        const qsizetype at = src.indexOf(QStringLiteral("applyHostTxVoiceDefault("));
        if (at < 0) continue;
        const QString statement = connectStatementAt(src, at);
        static const QRegularExpression context(
            QStringLiteral("^connect\\(&m_radioModel,\\s*&RadioModel::capabilitiesChanged,\\s*this,"));
        QVERIFY2(context.match(statement).hasMatch(), qPrintable(statement));
        return;
    }
    QFAIL("no applyHostTxVoiceDefault hook found");
}

// The default runs PROC's NOR; another radio afterwards gets the values back
// that it replaced.
void Hl2AetherTxDefaultTest::theDefaultRunsProcNorAndAnotherRadioGetsItsValuesBack()
{
    clearStored();
    AudioEngine engine;
    engine.applyHostTxVoiceDefault(true);
    const ClientComp* comp = engine.clientCompTx();
    QVERIFY(comp->isEnabled());
    QCOMPARE(comp->thresholdDb(), -18.0f);
    QCOMPARE(comp->ratio(), 2.5f);
    QCOMPARE(comp->attackMs(), 5.0f);
    QCOMPARE(comp->releaseMs(), 120.0f);
    QCOMPARE(comp->kneeDb(), 6.0f);
    QCOMPARE(comp->makeupDb(), 4.0f);
    QCOMPARE(comp->driveDb(), 0.0f);
    QVERIFY(comp->limiterEnabled());
    QCOMPARE(comp->limiterCeilingDb(), -1.0f);
    QCOMPARE(comp->phaseRotatorStages(), 0);
    QVERIFY(!engine.clientEqTx()->isEnabled());   // Thetis's default: TX EQ off
    QVERIFY(!engine.rn2TxEnabled());               // no TX noise reduction

    // Another radio: off, and AetherTX's own values back (AudioEngine.cpp's
    // loadClientCompSettings defaults).
    QVERIFY(engine.applyHostTxVoiceDefault(false));
    QVERIFY(!comp->isEnabled());
    QCOMPARE(comp->ratio(), 3.0f);
    QCOMPARE(comp->attackMs(), 20.0f);
    QCOMPARE(comp->releaseMs(), 200.0f);
    QCOMPARE(comp->makeupDb(), 0.0f);
    QVERIFY(!AppSettings::instance().contains(kKey));
}

int main(int argc, char** argv)
{
    TestSettingsProfile profile(QStringLiteral("hl2-aethertx-default-test"));
    if (!profile.isValid()) {
        return 1;
    }
    QCoreApplication app(argc, argv);
    AppSettings::instance().load();
    Hl2AetherTxDefaultTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "hl2_aethertx_default_test.moc"
