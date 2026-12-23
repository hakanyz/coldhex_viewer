#ifndef COLDHEX_UI_EXPRESSIONEDIT_H
#define COLDHEX_UI_EXPRESSIONEDIT_H

#include "core/ElfSymbols.h"

#include <QLineEdit>
#include <QStringListModel>

#include <memory>

class QCompleter;

// Input line for expressions. Completes the names of variables, and after a
// point those of members.
class ExpressionEdit : public QLineEdit
{
    Q_OBJECT

public:
    explicit ExpressionEdit(QWidget *parent = nullptr);

    void setSymbols(std::shared_ptr<const ElfSymbols> symbols);
    // Marks the text as wrong until it is changed.
    void setRejected(bool rejected);

    // Proposals for the name that ends at the cursor.
    QStringList completions() const;

private:
    // The start of that name.
    int nameStart() const;
    void showCompletions();
    void insertCompletion(const QString &name);

    std::shared_ptr<const ElfSymbols> m_symbols;
    QStringListModel m_model;
    QCompleter *m_completer = nullptr;
};

#endif // COLDHEX_UI_EXPRESSIONEDIT_H
