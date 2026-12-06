#include "Navigation.h"

#include <QCoreApplication>

Navigation *Navigation::instance()
{
    static Navigation *navigation = new Navigation(QCoreApplication::instance());
    return navigation;
}

Navigation::Navigation(QObject *parent)
    : QObject(parent)
{
}
