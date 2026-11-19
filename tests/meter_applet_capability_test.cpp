// Radio Vitals must distinguish an unsupported PA-temperature instrument from
// one that merely has not received its first sample. Capability changes hide
// and restore both the gauge and its unit selector as radio families change.
// A radio that declares both PA instruments gets PA current on its own
// row beside the temperature, on receive and transmit alike.

#include "gui/HGauge.h"
#include "gui/MeterApplet.h"
#include "models/MeterModel.h"
#include "TestSettingsProfile.h"

#include <QApplication>
#include <QAccessible>
#include <QFile>
#include <QPushButton>

#include <cstdio>

using namespace AetherSDR;

namespace {

int failures = 0;
QObject* g_nameChangedObject = nullptr;

void captureAccessibleNameUpdate(QAccessibleEvent* event)
{
    if (event->type() == QAccessible::NameChanged) {
        g_nameChangedObject = event->object();
    }
}

void check(bool condition, const char* description)
{
    std::printf("%s %s\n", condition ? "[ OK ]" : "[FAIL]", description);
    if (!condition) {
        ++failures;
    }
}

} // namespace

int main(int argc, char** argv)
{
    qputenv("AETHER_AUTOMATION", "1");
    TestSettingsProfile settingsProfile(
        QStringLiteral("aether-meter-applet-capability-test"));
    QApplication app(argc, argv);
    MeterApplet applet;

    QWidget* paTempWidget =
        applet.findChild<QWidget*>(QStringLiteral("mtrPaTempGauge"));
    QPushButton* unitButton =
        applet.findChild<QPushButton*>(QStringLiteral("mtrTempUnitButton"));

    check(paTempWidget != nullptr, "Radio Vitals exposes a PA-temperature gauge");
    check(unitButton != nullptr, "Radio Vitals exposes the temperature-unit selector");
    QWidget* paCurrentWidget =
        applet.findChild<QWidget*>(QStringLiteral("mtrPaCurrentGauge"));
    check(paCurrentWidget != nullptr,
          "Radio Vitals exposes a PA-current row for radios with both instruments");
    if (!paTempWidget || !unitButton) {
        return failures;
    }
    auto* paTempGauge = static_cast<HGauge*>(paTempWidget);
    auto* paCurrentGauge = static_cast<HGauge*>(paCurrentWidget);
    const auto currentRowHidden = [paCurrentGauge]() {
        return !paCurrentGauge || paCurrentGauge->isHidden();
    };
    check(currentRowHidden(), "the PA-current row is hidden before any radio connects");

    MeterModel model;
    MeterDef paTemp;
    paTemp.index = 1;
    paTemp.source = QStringLiteral("RAD");
    paTemp.name = QStringLiteral("PATEMP");
    paTemp.unit = QStringLiteral("degC");
    model.defineMeter(paTemp);
    applet.setMeterModel(&model);
    applet.setPaInstrumentTelemetryState(true, true, false);
    model.updateValues({1}, {static_cast<qint16>(55 * 64)});
    check(paTempGauge->value() == 55.0f,
          "a capable radio's live PA temperature reaches the gauge");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("55.0°C"),
          "a capable radio's live PA temperature labels the gauge");

    check(currentRowHidden(),
          "a temperature-only radio (Flex) shows no PA-current row");

    applet.setPaInstrumentTelemetryState(true, false, false);
    check(paTempGauge->isHidden(),
          "an unavailable PA-temperature capability hides the gauge");
    check(unitButton->isHidden(),
          "an unavailable PA-temperature capability hides the unit selector");
    check(paTempGauge->value() == 0.0f,
          "hiding unsupported telemetry clears the previous radio's value");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("PA Temp"),
          "hiding unsupported telemetry restores the neutral label");

    applet.setPaInstrumentTelemetryState(false, false, false);
    check(!paTempGauge->isHidden(),
          "disconnect restores the permissive PA-temperature surface");
    check(!unitButton->isHidden(),
          "disconnect restores the permissive unit selector");
    check(paTempGauge->value() == 0.0f,
          "disconnect does not restore the previous radio's temperature");

    applet.setPaInstrumentTelemetryState(true, true, false);
    check(!paTempGauge->isHidden(),
          "a later capable radio restores the PA-temperature gauge");
    check(paTempGauge->value() == 0.0f,
          "a later capable radio waits for its own temperature sample");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("PA Temp"),
          "a later capable radio starts with the neutral label");

    model.updateValues({1}, {static_cast<qint16>(70 * 64)});
    check(paTempGauge->value() == 70.0f,
          "the later capable radio's own sample reaches the gauge");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("70.0°C"),
          "the later capable radio's own sample labels the gauge");

    applet.setPaInstrumentTelemetryState(true, false, false);
    applet.setPaInstrumentTelemetryState(true, true, false);
    check(!paTempGauge->isHidden(),
          "re-enabling capability reveals the PA-temperature gauge");
    check(paTempGauge->value() == 0.0f,
          "re-enabled telemetry waits for a new sample instead of restoring stale data");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("PA Temp"),
          "re-enabled telemetry restores the neutral label");

    MeterDef paCurrent;
    paCurrent.index = 2;
    paCurrent.source = QStringLiteral("RAD");
    paCurrent.name = QStringLiteral("PACURRENT");
    paCurrent.unit = QStringLiteral("Amps");
    paCurrent.low = 0.0;
    paCurrent.high = 20.0;
    model.defineMeter(paCurrent);

    const QAccessible::UpdateHandler previousHandler =
        QAccessible::installUpdateHandler(captureAccessibleNameUpdate);
    const bool wasAccessible = QAccessible::isActive();
    QAccessible::setActive(true);
    g_nameChangedObject = nullptr;
    applet.setPaInstrumentTelemetryState(true, false, true);
    check(!paTempGauge->isHidden(),
          "PA-current capability reuses the unavailable temperature row");
    check(unitButton->isHidden(),
          "the temperature-unit selector stays hidden for PA current");
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("PA Current"),
          "PA-current capability starts with a neutral label");
    check(paTempGauge->accessibleName() == QStringLiteral("PA drain current"),
          "PA-current capability exposes the selected instrument to assistive technology");
    check(currentRowHidden(),
          "a current-only radio (IC-9700) keeps the reused row, not a second one");
    if (QAccessible::isActive()) {
        check(g_nameChangedObject == paTempGauge,
              "changing instruments emits NameChanged for the reused gauge");
    }
    QAccessible::installUpdateHandler(previousHandler);
    QAccessible::setActive(wasAccessible);
    check(paTempGauge->property("gaugeYellowStart").toFloat() == 18.0f
              && paTempGauge->property("gaugeRedStart").toFloat() == 20.0f,
          "the IC-9700 warns at its documented 18 A maximum and redlines at full scale");

    applet.setTransmitting(true);
    model.updateValues({2}, {static_cast<qint16>(10 * 256)});
    check(paTempGauge->value() == 10.0f,
          "a calibrated PA-current sample reaches the reused gauge");
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("10.0 A"),
          "the PA-current sample shows the value and amperes without a redundant prefix");

    applet.setPaInstrumentTelemetryState(true, false, true);
    check(paTempGauge->value() == 10.0f,
          "an identical capability refresh preserves the live PA-current sample");
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("10.0 A"),
          "an identical capability refresh does not flash the neutral label");

    applet.setTransmitting(false);
    check(paTempGauge->value() == 0.0f,
          "unkey clears the PA-current gauge immediately");
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("PA Current"),
          "unkey restores the neutral PA-current label");

    model.updateValues({2}, {static_cast<qint16>(8 * 256)});
    check(paTempGauge->value() == 0.0f,
          "a late PA-current reply after unkey cannot restore a stale reading");

    // A radio that declares both instruments keeps temperature on its
    // row and gets PA current on a row of its own. Current never overwrites
    // the temperature face.
    applet.setPaInstrumentTelemetryState(true, true, true);
    model.updateValues({2}, {static_cast<qint16>(12 * 256)});
    model.updateValues({1}, {static_cast<qint16>(61 * 64)});
    check(!unitButton->isHidden(),
          "temperature/current coexistence keeps the temperature-unit selector");
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("61.0°C"),
          "PA temperature wins when both telemetry capabilities are declared");
    check(paTempGauge->accessibleName() == QStringLiteral("PA temperature"),
          "temperature priority restores the accessible instrument name");
    model.updateValues({2}, {static_cast<qint16>(14 * 256)});
    check(paTempGauge->property("gaugeLabel").toString()
              == QStringLiteral("61.0°C"),
          "PA current cannot overwrite the preferred temperature instrument");

    if (paCurrentGauge) {
        check(!paCurrentGauge->isHidden(),
              "both instruments declared shows the PA-current row beside the temperature");
        check(paCurrentGauge->accessibleName() == QStringLiteral("PA current"),
              "the PA-current row has its own accessible name");
        check(!paCurrentGauge->accessibleDescription().isEmpty()
                  && !paCurrentGauge->accessibleDescription().contains(
                      QStringLiteral("calibrat"), Qt::CaseInsensitive),
              "the PA-current row describes itself and claims no calibration");
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("14.00 A"),
              "the PA-current row reads on receive (not keyed), in amps to 2 decimals");
        check(paCurrentGauge->property("gaugeMax").toFloat() == 20.0f,
              "the PA-current row's scale is the radio's own PACURRENT definition");

        // HL2-shaped definition: the converter's top count is about 2.07 A.
        paCurrent.high = 2.0696;
        model.defineMeter(paCurrent);
        applet.setPaInstrumentTelemetryState(true, true, false);
        check(currentRowHidden(),
              "withdrawing the current capability hides the PA-current row");
        applet.setPaInstrumentTelemetryState(true, true, true);
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("PA Current"),
              "a capability edge clears the previous PA-current reading");
        check(qAbs(paCurrentGauge->property("gaugeMax").toFloat() - 2.0696f) < 1e-4f,
              "an HL2-shaped definition sets a 0-2.07 A scale");
        check(paCurrentGauge->property("gaugeTicks").toString()
                  == QStringLiteral("0,0.5,1,1.5,2"),
              "the 0-2.07 A scale ticks every half ampere");
        model.updateValues({2}, {static_cast<qint16>(130)}); // 130/256 A
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("0.51 A"),
              "a sub-ampere reading shows 2 decimals");
        applet.setTransmitting(true);
        model.updateValues({2}, {static_cast<qint16>(256)});
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("1.00 A"),
              "the PA-current row keeps reading while transmitting");
        applet.setTransmitting(false);
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("1.00 A"),
              "unkey does not blank a reading the radio reports on receive too");
    }

    applet.setPaInstrumentTelemetryState(false, false, false);
    check(currentRowHidden(), "disconnect hides the PA-current row");
    if (paCurrentGauge) {
        check(paCurrentGauge->property("gaugeLabel").toString()
                  == QStringLiteral("PA Current"),
              "disconnect clears the PA-current row's reading");
    }
    check(!paTempGauge->isHidden(),
          "disconnect restores the permissive PA-temperature surface after current");
    check(paTempGauge->property("gaugeLabel").toString() == QStringLiteral("PA Temp"),
          "disconnect clears the previous radio's PA-current sample");

    // Pin both production fan-outs. This focused target intentionally does not
    // link MainWindow; without these guards, deleting either
    // connection leaves all widget-level tests green while the shipping app
    // never selects the current face or clears it at unkey.
    QFile mainWindowSource(QStringLiteral(AETHER_SOURCE_DIR "/src/gui/MainWindow.cpp"));
    check(mainWindowSource.open(QIODevice::ReadOnly),
          "the capability test can inspect MainWindow's shipping fan-out");
    const QByteArray capabilityWiring = mainWindowSource.readAll();
    check(capabilityWiring.contains("setPaInstrumentTelemetryState("),
          "MainWindow wires normalized PA-instrument capabilities to Radio Vitals");
    check(capabilityWiring.contains("caps.hasPaCurrentTelemetry"),
          "MainWindow includes PA-current capability in that atomic update");

    QFile meterAppletSource(QStringLiteral(AETHER_SOURCE_DIR "/src/gui/MeterApplet.cpp"));
    check(meterAppletSource.open(QIODevice::ReadOnly),
          "the capability test can inspect the accessible-name implementation");
    check(meterAppletSource.readAll().contains("QAccessible::NameChanged"),
          "dynamic PA-instrument names notify assistive technology");

    QFile sessionSource(QStringLiteral(AETHER_SOURCE_DIR "/src/gui/MainWindow_Session.cpp"));
    check(sessionSource.open(QIODevice::ReadOnly),
          "the capability test can inspect the shipping radio-TX fan-out");
    const QByteArray txWiring = sessionSource.readAll();
    check(txWiring.contains("meterApplet()->setTransmitting(tx);"),
          "authoritative radio-TX edges drive the Radio Vitals current face");

    QFile appletPanelSource(QStringLiteral(AETHER_SOURCE_DIR "/src/gui/AppletPanel.cpp"));
    check(appletPanelSource.open(QIODevice::ReadOnly),
          "the capability test can inspect the optimistic meter fan-out");
    check(!appletPanelSource.readAll().contains(
              "m_meterApplet->setTransmitting(transmitting);"),
          "optimistic MOX and direct-amplifier edges cannot clear PA current early");

    return failures == 0 ? 0 : 1;
}
