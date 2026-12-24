#include "ui/RevertConfirmDialog.hpp"

#include <QApplication>
#include <QPushButton>
#include <QTest>

using namespace nvwayland;

class TestRevertConfirmDialog : public QObject {
    Q_OBJECT

private slots:
    void defaultsUseTenSeconds() {
        RevertConfirmDialog dialog("Test change");
        QCOMPARE(dialog.timeoutSeconds(), 10);
        QCOMPARE(dialog.remainingSeconds(), 10);
    }

    void keepAcceptsAndStopsTimer() {
        RevertConfirmDialog dialog("Test change", nullptr, 30);
        dialog.start();
        QCOMPARE(dialog.remainingSeconds(), 30);
        QCOMPARE(dialog.result(), 0);
        auto* keepButton = dialog.findChild<QPushButton*>();
        QVERIFY(keepButton != nullptr);
        keepButton->click();
        QCOMPARE(dialog.result(), QDialog::Accepted);
    }

    void revertRejects() {
        RevertConfirmDialog dialog("Test change", nullptr, 30);
        dialog.start();
        QPushButton* revertButton = nullptr;
        for (QPushButton* button : dialog.findChildren<QPushButton*>()) {
            if (button->text() == QCoreApplication::translate("RevertConfirmDialog", "Revert now")) {
                revertButton = button;
                break;
            }
        }
        QVERIFY(revertButton != nullptr);
        revertButton->click();
        QCOMPARE(dialog.result(), QDialog::Rejected);
    }

    void expiryRejectsAndEmitsExpired() {
        RevertConfirmDialog dialog("Test change", nullptr, 1);
        bool expired = false;
        connect(&dialog, &RevertConfirmDialog::expired, this, [&expired]() { expired = true; });
        dialog.start();
        QTest::qWait(1600);
        QCOMPARE(dialog.remainingSeconds(), 0);
        QVERIFY(expired);
        QCOMPARE(dialog.result(), QDialog::Rejected);
    }

    void countdownDecrements() {
        RevertConfirmDialog dialog("Test change", nullptr, 2);
        dialog.start();
        QTest::qWait(1100);
        QCOMPARE(dialog.remainingSeconds(), 1);
        QTest::qWait(1100);
        QCOMPARE(dialog.remainingSeconds(), 0);
    }
};

QTEST_MAIN(TestRevertConfirmDialog)
#include "test_revert_confirm_dialog.moc"
