#include "ui/RevertConfirmDialog.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace nvwayland {

RevertConfirmDialog::RevertConfirmDialog(const QString& description, QWidget* parent, int timeoutSeconds)
    : QDialog(parent), m_timeoutSeconds(std::max(1, timeoutSeconds)), m_remainingSeconds(std::max(1, timeoutSeconds)) {
    setWindowTitle(tr("Confirm change"));
    setModal(true);
    setWindowModality(Qt::WindowModal);

    auto* layout = new QVBoxLayout(this);

    m_descriptionLabel = new QLabel(description, this);
    m_descriptionLabel->setWordWrap(true);
    layout->addWidget(m_descriptionLabel);

    m_countdownLabel = new QLabel(this);
    layout->addWidget(m_countdownLabel);

    auto* buttonLayout = new QHBoxLayout();
    m_keepButton = new QPushButton(tr("Keep changes"), this);
    m_revertButton = new QPushButton(tr("Revert now"), this);
    buttonLayout->addStretch();
    buttonLayout->addWidget(m_keepButton);
    buttonLayout->addWidget(m_revertButton);
    layout->addLayout(buttonLayout);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &RevertConfirmDialog::onTimeout);
    connect(m_keepButton, &QPushButton::clicked, this, &RevertConfirmDialog::onKeepClicked);
    connect(m_revertButton, &QPushButton::clicked, this, &RevertConfirmDialog::onRevertClicked);

    updateCountdownLabel();
}

void RevertConfirmDialog::start() {
    m_remainingSeconds = m_timeoutSeconds;
    m_expired = false;
    updateCountdownLabel();
    m_timer->start();
}

bool RevertConfirmDialog::confirmWithAutoRevert(const QString& description, const std::function<void()>& apply,
                                                const std::function<void()>& revert, QWidget* parent,
                                                int timeoutSeconds) {
    if (apply) {
        apply();
    }
    RevertConfirmDialog dialog(description, parent, timeoutSeconds);
    bool reverted = false;
    QObject::connect(&dialog, &RevertConfirmDialog::expired, &dialog, [&reverted]() { reverted = true; });
    dialog.start();
    const int result = dialog.exec();
    if (result == QDialog::Rejected || reverted) {
        if (revert) {
            revert();
        }
        return false;
    }
    return result == QDialog::Accepted;
}

void RevertConfirmDialog::onTimeout() {
    --m_remainingSeconds;
    if (m_remainingSeconds <= 0) {
        m_expired = true;
        m_timer->stop();
        emit expired();
        reject();
        return;
    }
    updateCountdownLabel();
}

void RevertConfirmDialog::onKeepClicked() {
    m_timer->stop();
    accept();
}

void RevertConfirmDialog::onRevertClicked() {
    m_timer->stop();
    reject();
}

void RevertConfirmDialog::updateCountdownLabel() {
    if (m_countdownLabel) {
        m_countdownLabel->setText(tr("Reverting automatically in %1 seconds…").arg(m_remainingSeconds));
    }
}

} // namespace nvwayland
