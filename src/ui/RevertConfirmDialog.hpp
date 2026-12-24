#pragma once

#include <QDialog>

#include <functional>

class QLabel;
class QPushButton;
class QTimer;

namespace nvwayland {

class RevertConfirmDialog : public QDialog {
    Q_OBJECT
public:
    static constexpr int kDefaultTimeoutSeconds = 10;

    explicit RevertConfirmDialog(const QString& description, QWidget* parent = nullptr,
                                 int timeoutSeconds = kDefaultTimeoutSeconds);

    int remainingSeconds() const { return m_remainingSeconds; }
    int timeoutSeconds() const { return m_timeoutSeconds; }
    void start();

    // Runs apply(), shows the dialog, and runs revert() when the user
    // cancels or the countdown expires. Returns true only when the user
    // explicitly clicked "Keep changes".
    static bool confirmWithAutoRevert(const QString& description, const std::function<void()>& apply,
                                      const std::function<void()>& revert, QWidget* parent = nullptr,
                                      int timeoutSeconds = kDefaultTimeoutSeconds);

signals:
    void expired();

private slots:
    void onTimeout();
    void onKeepClicked();
    void onRevertClicked();

private:
    void updateCountdownLabel();

    QLabel* m_descriptionLabel = nullptr;
    QLabel* m_countdownLabel = nullptr;
    QPushButton* m_keepButton = nullptr;
    QPushButton* m_revertButton = nullptr;
    QTimer* m_timer = nullptr;
    int m_timeoutSeconds = kDefaultTimeoutSeconds;
    int m_remainingSeconds = kDefaultTimeoutSeconds;
    bool m_expired = false;
};

} // namespace nvwayland
