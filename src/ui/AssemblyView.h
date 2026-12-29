#ifndef COLDHEX_UI_ASSEMBLYVIEW_H
#define COLDHEX_UI_ASSEMBLYVIEW_H

#include <QListView>

#include <optional>

class AssemblyModel;

// Shows an AssemblyModel, with a mark where the program stands.
class AssemblyView : public QListView
{
    Q_OBJECT

public:
    explicit AssemblyView(AssemblyModel &model, QWidget *parent = nullptr);

    // The address where the program stands; nothing for none.
    void setHeldAddress(std::optional<quint32> address);
    std::optional<quint32> heldAddress() const { return m_heldAddress; }
    void showAddress(quint32 address);

private:
    void showHeld();
    void copySelected() const;

    AssemblyModel &m_model;
    std::optional<quint32> m_heldAddress;
};

#endif // COLDHEX_UI_ASSEMBLYVIEW_H
