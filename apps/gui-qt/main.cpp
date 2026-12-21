/// @file main.cpp
/// @brief Entry point for tfm-gui (Qt6 Desktop Application).
#include <QApplication>

#include "FileManagerController.h"
#include "IconFactory.h"
#include "LocalFileSystem.h"
#include "MainWindow.h"

int main(int argc, char* argv[]) {
    QApplication app{argc, argv};
    app.setWindowIcon(tfm::gui::loadIcon(tfm::gui::IconId::AppGui));
    tfm::file::LocalFileSystem fs{};
    tfm::qt::FileManagerController controller{fs};
    tfm::gui::MainWindow window{controller};
    static_cast<void>(window.applyDarkTheme());
    window.show();
    return app.exec();
}
