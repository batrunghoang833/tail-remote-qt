#include "ui/LogViewerDialog.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QScrollBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

LogViewerDialog::LogViewerDialog(QWidget *parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("TailRemote Qt — Nhật ký lỗi & Chẩn đoán (Diagnostic Logs)"));
    resize(920, 580);
    setStyleSheet(QStringLiteral(R"(
        QDialog {
            background-color: #0b0e15;
            color: #f1f5f9;
        }
        QLabel#TitleLbl {
            font-size: 16px;
            font-weight: 800;
            color: #ffffff;
        }
        QLabel#PathLbl {
            font-size: 11px;
            color: #94a3b8;
            font-family: "JetBrains Mono", monospace;
        }
        QPlainTextEdit {
            background-color: #07090e;
            color: #e2e8f0;
            border: 1px solid #1f293d;
            border-radius: 9px;
            padding: 8px;
            font-family: "JetBrains Mono", "Fira Code", monospace;
            font-size: 11px;
        }
        QCheckBox {
            color: #cbd5e1;
            font-size: 12px;
            font-weight: 600;
        }
        QPushButton {
            background-color: #1a2234;
            color: #e2e8f0;
            border: 1px solid #2b3752;
            border-radius: 8px;
            padding: 8px 14px;
            font-size: 12px;
            font-weight: 600;
        }
        QPushButton:hover {
            background-color: #24304a;
        }
        QPushButton#CopyFeedbackBtn {
            background-color: #2563eb;
            border-color: #3b82f6;
            color: #ffffff;
            font-size: 13px;
            font-weight: 700;
            padding: 8px 18px;
        }
        QPushButton#CopyFeedbackBtn:hover {
            background-color: #1d4ed8;
        }
    )"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto *topRow = new QHBoxLayout();
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto *titleLbl = new QLabel(QStringLiteral("Nhật ký hoạt động & Báo cáo lỗi (Feedback Logs)"), this);
    titleLbl->setObjectName(QStringLiteral("TitleLbl"));
    m_pathLabel = new QLabel(
        QStringLiteral("File log tự động lưu tại: %1").arg(DiagnosticLogger::instance().latestLogPath()), this);
    m_pathLabel->setObjectName(QStringLiteral("PathLbl"));
    m_pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    titleCol->addWidget(titleLbl);
    titleCol->addWidget(m_pathLabel);

    m_summaryLabel = new QLabel(this);
    m_summaryLabel->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 700; color: #fbbf24;"));

    topRow->addLayout(titleCol, 1);
    topRow->addWidget(m_summaryLabel);
    layout->addLayout(topRow);

    auto *filterRow = new QHBoxLayout();
    m_onlyIssuesCheck = new QCheckBox(QStringLiteral("Chỉ hiện Cảnh báo & Lỗi (Warnings / Errors)"), this);
    auto *hintLbl = new QLabel(
        QStringLiteral("Mật khẩu & mã truy cập (token) đã được tự động ẩn (<REDACTED>) để an toàn khi gửi."), this);
    hintLbl->setStyleSheet(QStringLiteral("color: #64748b; font-size: 11px;"));
    filterRow->addWidget(m_onlyIssuesCheck);
    filterRow->addStretch(1);
    filterRow->addWidget(hintLbl);
    layout->addLayout(filterRow);

    m_textEdit = new QPlainTextEdit(this);
    m_textEdit->setReadOnly(true);
    m_textEdit->setMaximumBlockCount(2500);
    layout->addWidget(m_textEdit, 1);

    auto *btnRow = new QHBoxLayout();
    auto *openFolderBtn = new QPushButton(QStringLiteral("📂 Mở thư mục Log"), this);
    auto *saveFileBtn = new QPushButton(QStringLiteral("💾 Lưu ra File…"), this);
    auto *clearBtn = new QPushButton(QStringLiteral("🗑 Xóa màn hình"), this);
    auto *closeBtn = new QPushButton(QStringLiteral("Đóng"), this);

    m_copyReportBtn = new QPushButton(QStringLiteral("📋 Copy Báo Cáo Lỗi (Dán gửi Feedback)"), this);
    m_copyReportBtn->setObjectName(QStringLiteral("CopyFeedbackBtn"));
    m_copyReportBtn->setDefault(true);

    btnRow->addWidget(openFolderBtn);
    btnRow->addWidget(saveFileBtn);
    btnRow->addWidget(clearBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(m_copyReportBtn);
    btnRow->addWidget(closeBtn);
    layout->addLayout(btnRow);

    connect(m_onlyIssuesCheck, &QCheckBox::toggled, this, &LogViewerDialog::rebuildLogView);
    connect(openFolderBtn, &QPushButton::clicked, this, &LogViewerDialog::onOpenFolderClicked);
    connect(saveFileBtn, &QPushButton::clicked, this, &LogViewerDialog::onSaveToFileClicked);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        DiagnosticLogger::instance().clearMemoryCounters();
        rebuildLogView();
    });
    connect(m_copyReportBtn, &QPushButton::clicked, this, &LogViewerDialog::onCopyFeedbackClicked);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);

    connect(&DiagnosticLogger::instance(), &DiagnosticLogger::entryAdded,
            this, &LogViewerDialog::onEntryAdded);

    rebuildLogView();
}

void LogViewerDialog::copyFeedbackReportToClipboard() {
    if (QClipboard *cb = QGuiApplication::clipboard()) {
        cb->setText(DiagnosticLogger::instance().buildFeedbackReport(180));
    }
}

void LogViewerDialog::rebuildLogView() {
    m_textEdit->clear();
    const QList<LogEntry> entries = DiagnosticLogger::instance().entriesSnapshot();
    const bool onlyIssues = m_onlyIssuesCheck->isChecked();

    for (const LogEntry &e : entries) {
        if (onlyIssues && e.severity == LogSeverity::Info) {
            continue;
        }
        appendEntryFormatted(e);
    }

    m_summaryLabel->setText(QStringLiteral("%1 lỗi · %2 cảnh báo")
                                .arg(DiagnosticLogger::instance().errorCount())
                                .arg(DiagnosticLogger::instance().warningCount()));
}

void LogViewerDialog::onEntryAdded(const LogEntry &entry) {
    m_summaryLabel->setText(QStringLiteral("%1 lỗi · %2 cảnh báo")
                                .arg(DiagnosticLogger::instance().errorCount())
                                .arg(DiagnosticLogger::instance().warningCount()));
    if (m_onlyIssuesCheck->isChecked() && entry.severity == LogSeverity::Info) {
        return;
    }
    appendEntryFormatted(entry);
}

void LogViewerDialog::appendEntryFormatted(const LogEntry &entry) {
    QString color = QStringLiteral("#cbd5e1");
    if (entry.severity == LogSeverity::Error) {
        color = QStringLiteral("#f87171");
    } else if (entry.severity == LogSeverity::Warn) {
        color = QStringLiteral("#fbbf24");
    } else if (entry.category == QLatin1String("RTC") || entry.category == QLatin1String("NET")) {
        color = QStringLiteral("#93c5fd");
    } else if (entry.category == QLatin1String("INPUT") || entry.category == QLatin1String("WAYLAND")) {
        color = QStringLiteral("#6ee7b7");
    }

    const QString escaped = entry.formattedLine().toHtmlEscaped();
    m_textEdit->appendHtml(QStringLiteral("<span style=\"color:%1;\">%2</span>").arg(color, escaped));
    if (QScrollBar *sb = m_textEdit->verticalScrollBar()) {
        sb->setValue(sb->maximum());
    }
}

void LogViewerDialog::onCopyFeedbackClicked() {
    copyFeedbackReportToClipboard();
    m_copyReportBtn->setText(QStringLiteral("✅ Đã Copy! Hãy dán (Ctrl+V) gửi cho tôi"));
    QTimer::singleShot(2600, this, [this]() {
        m_copyReportBtn->setText(QStringLiteral("📋 Copy Báo Cáo Lỗi (Dán gửi Feedback)"));
    });
}

void LogViewerDialog::onSaveToFileClicked() {
    const QString defaultName = QDir::homePath() +
                                QStringLiteral("/tailremote-qt-feedback-%1.md")
                                    .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString path = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Lưu báo cáo chẩn đoán"),
        defaultName,
        QStringLiteral("Markdown / Log (*.md *.log *.txt)"));
    if (path.isEmpty()) {
        return;
    }
    QFile out(path);
    if (out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        out.write(DiagnosticLogger::instance().buildFeedbackReport(400).toUtf8());
        out.close();
    }
}

void LogViewerDialog::onOpenFolderClicked() {
    QDesktopServices::openUrl(QUrl::fromLocalFile(DiagnosticLogger::instance().logDirectoryPath()));
}
