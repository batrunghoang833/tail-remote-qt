#pragma once

#include "diag/DiagnosticLogger.h"
#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>

class LogViewerDialog : public QDialog {
    Q_OBJECT

public:
    explicit LogViewerDialog(QWidget *parent = nullptr);

    // Quick helper that copies the feedback report directly to clipboard without even opening the dialog
    static void copyFeedbackReportToClipboard();

private slots:
    void onEntryAdded(const LogEntry &entry);
    void rebuildLogView();
    void onCopyFeedbackClicked();
    void onSaveToFileClicked();
    void onOpenFolderClicked();

private:
    void appendEntryFormatted(const LogEntry &entry);

    QLabel *m_pathLabel = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QCheckBox *m_onlyIssuesCheck = nullptr;
    QPlainTextEdit *m_textEdit = nullptr;
    QPushButton *m_copyReportBtn = nullptr;
};
