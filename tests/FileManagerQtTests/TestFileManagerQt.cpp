/// @file TestFileManagerQt.cpp
/// @brief Offscreen Qt6 GoogleTest runner for FileManagerQt tests.
#include <QApplication>

#include <gtest/gtest.h>

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app{argc, argv};
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
