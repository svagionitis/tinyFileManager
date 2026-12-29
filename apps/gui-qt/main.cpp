/// @file main.cpp
/// @brief Entry point for tfm-gui (Qt6 Desktop Application).
#include <memory>

#include <QApplication>

#include "FileManagerController.h"
#include "HttpClientConfig.h"
#include "I18nManager.h"
#include "IconFactory.h"
#include "LocalFileSystem.h"
#include "MainWindow.h"
#include "ThemePalette.h"

int main(int argc, char* argv[]) {
    QApplication app{argc, argv};
    app.setWindowIcon(tfm::gui::loadIcon(tfm::gui::IconId::AppGui));
    tfm::file::LocalFileSystem fs{};
    std::unique_ptr<tfm::scraper::IHttpClient> http{
        tfm::scraper::makeHttpClient(tfm::scraper::HttpClientConfig{})};
    tfm::qt::FileManagerController controller{fs};
    if (http) {
        controller.setHttpClient(http.get());
    }
    tfm::gui::I18nManager i18n{};
    (void)i18n.applyLanguage(app, controller.appConfig().language);
    static_cast<void>(tfm::gui::applyDarkTheme(app));
    tfm::gui::MainWindow window{controller};
    window.show();
    return app.exec();
}
