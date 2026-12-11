#include "diagnostics/Logger.hpp"
#include <gtest/gtest.h>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

TEST(LoggerTest, CreatesLogInUnicodeDirectory)
{
    QTemporaryDir temp;
    ASSERT_TRUE(temp.isValid());
    const QString directory = QDir(temp.path()).filePath(QString::fromUtf8("журнал"));
    ASSERT_TRUE(dr::logging::initialize(directory));
    DR_LOG_INFO("unicode path test");
    const QString file = dr::logging::currentFile();
    dr::logging::shutdown();
    QFile log(file);
    ASSERT_TRUE(log.open(QIODevice::ReadOnly));
    EXPECT_TRUE(log.readAll().contains("unicode path test"));
}
