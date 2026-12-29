/// @file main.cpp
/// @brief Entry point for tfm-gui (Qt6 Desktop Application).
#include <cstddef>
#include <cstdint>

#include <memory>
#include <string>

#include <QApplication>
#include <QMetaObject>
#include <QPointer>
#include <QString>

#include "FileManagerController.h"
#include "HttpClientConfig.h"
#include "I18nManager.h"
#include "IconFactory.h"
#include "LocalFileSystem.h"
#include "MainWindow.h"
#include "NullHttpClient.h"
#include "PlatformPaths.h"
#include "ScraperRegistry.h"
#include "ThemePalette.h"

int main(int argc, char* argv[]) {
    QApplication app{argc, argv};
    app.setWindowIcon(tfm::gui::loadIcon(tfm::gui::IconId::AppGui));
    tfm::file::LocalFileSystem fs{};
    tfm::qt::FileManagerController controller{fs};
    QPointer<tfm::qt::FileManagerController> ctrlRef{&controller};

    tfm::scraper::HttpClientConfig httpCfg{};
    httpCfg.onLog = [ctrlRef](const tfm::scraper::HttpLogEvent& ev) {
        if (!ctrlRef) {
            return;
        }
        // Copy non-owning string_view fields before crossing thread boundary.
        const std::string method{ev.method};
        const std::string host{ev.host};
        const std::string error{ev.error};
        const std::uint16_t status{ev.statusCode};
        const std::uint32_t elapsed{ev.elapsedMs};
        const std::size_t bytes{ev.bodyBytes};
        QMetaObject::invokeMethod(
            ctrlRef.data(),
            [ctrlRef, method, host, error, status, elapsed, bytes]() {
                if (!ctrlRef) {
                    return;
                }
                tfm::scraper::HttpLogEvent copy{};
                copy.method = method;
                copy.host = host;
                copy.error = error;
                copy.statusCode = status;
                copy.elapsedMs = elapsed;
                copy.bodyBytes = bytes;
                ctrlRef->recordHttpLog(copy);
            },
            Qt::QueuedConnection);
    };

    std::unique_ptr<tfm::scraper::IHttpClient> http{tfm::scraper::makeHttpClient(httpCfg)};
    if (!http) {
        http = std::make_unique<tfm::scraper::NullHttpClient>();
    }
    controller.setHttpClient(http.get());
    (void)controller.attachHttpCache(
        QString::fromStdString(tfm::file::PlatformPaths::configDir() + "/http_cache.sqlite"));

    tfm::scraper::ScraperRegistry registry{};
    registry.registerBuiltins(*http, nullptr, controller.responseCache());
    controller.setScraperRegistry(&registry);

    tfm::gui::I18nManager i18n{};
    (void)i18n.applyLanguage(app, controller.appConfig().language);
    static_cast<void>(tfm::gui::applyDarkTheme(app));
    tfm::gui::MainWindow window{controller};
    window.show();
    const int rc{app.exec()};

    // Clear raw pointers before registry and http unwind.
    controller.setScraperRegistry(nullptr);
    controller.setHttpClient(nullptr);
    return rc;
}
