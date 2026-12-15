// SPDX-License-Identifier: GPL-3.0-or-later
#include "toolbaricons.h"

#include <QAbstractButton>
#include <QAction>
#include <QEvent>
#include <QPainter>
#include <QSvgRenderer>
#include <QToolButton>

#include <functional>
#include <utility>

// Explicitly reference the resource object in the static GUI library.
static void initializeToolbarResources()
{
    Q_INIT_RESOURCE(toolbar_icons);
}

namespace NanoScanStudio::ToolbarIcons {
namespace {

using namespace Qt::StringLiterals;

QIcon loadIcon(QStringView name, bool dark)
{
    static const bool registered = [] {
        initializeToolbarResources();
        return true;
    }();
    Q_UNUSED(registered)

    auto path = dark ? u":/nanoscan/icons/dark/"_s : u":/nanoscan/icons/light/"_s;
    path.append(name).append(u".svg"_s);
    QSvgRenderer svg(path);
    QIcon result;
    if (!svg.isValid())
        return result;

    for (const int side : {16, 24, 32, 48, 64}) {
        QPixmap pixmap(side, side);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            svg.render(&painter);
        }
        result.addPixmap(pixmap);
    }
    return result;
}

class PaletteIcon final : public QObject
{
public:
    PaletteIcon(QObject *target, QWidget *source, QPalette::ColorRole background, QLatin1StringView name,
                std::function<void(const QIcon &)> apply)
        : QObject(target)
        , m_source(source)
        , m_background(background)
        , m_name(name)
        , m_apply(std::move(apply))
    {
        refresh();
        source->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ThemeChange)
            refresh();
        return false;
    }

private:
    void refresh()
    {
        const bool dark = m_source->palette().color(QPalette::Active, m_background).lightness() < 128;
        if (dark == m_dark && m_initialized)
            return;
        m_dark = dark;
        m_initialized = true;
        m_apply(loadIcon(m_name, dark));
    }

    QWidget *m_source;
    QPalette::ColorRole m_background;
    QString m_name;
    std::function<void(const QIcon &)> m_apply;
    bool m_dark = false;
    bool m_initialized = false;
};

} // namespace

void set(QAbstractButton *button, QLatin1StringView name)
{
    const auto background = qobject_cast<QToolButton *>(button) ? QPalette::Window : QPalette::Button;
    new PaletteIcon(button, button, background, name, [button](const QIcon &icon) { button->setIcon(icon); });
}

void set(QAction *action, QWidget *toolbar, QLatin1StringView name)
{
    new PaletteIcon(action, toolbar, QPalette::Window, name, [action](const QIcon &icon) { action->setIcon(icon); });
}

QIcon forButton(const QWidget &button, QLatin1StringView name)
{
    return loadIcon(QString(name), button.palette().color(QPalette::Active, QPalette::Button).lightness() < 128);
}

} // namespace NanoScanStudio::ToolbarIcons
