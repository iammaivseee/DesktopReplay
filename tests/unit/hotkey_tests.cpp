#include "app/GlobalHotkey.hpp"

#include <gtest/gtest.h>
#include <windows.h>
#include <future>
#include <thread>

TEST(GlobalHotkeyTest, NormalizesModifierOrder)
{
    EXPECT_EQ(dr::GlobalHotkey::normalizedSequence("Shift+Ctrl+F10"),
              dr::GlobalHotkey::normalizedSequence("Ctrl+Shift+F10"));
    EXPECT_EQ(dr::GlobalHotkey::normalizedSequence(" Alt+F11 "), "Alt+F11");
}

TEST(GlobalHotkeyTest, RejectsInvalidAndMultiStepShortcuts)
{
    for (const auto* sequence : {"", "F10", "Ctrl", "Ctrl+F10, Ctrl+F11", "Alt+UnknownKey"}) {
        EXPECT_TRUE(dr::GlobalHotkey::normalizedSequence(sequence).isEmpty()) << sequence;
        dr::GlobalHotkey hotkey;
        EXPECT_FALSE(hotkey.registerHotkey(1, sequence, false)) << sequence;
        EXPECT_FALSE(hotkey.isActive(1));
        EXPECT_FALSE(hotkey.lastError().isEmpty());
    }
}

TEST(GlobalHotkeyTest, ReportsConflictWithoutInstallingFallback)
{
    std::promise<bool> registered;
    std::promise<void> release;
    auto done = release.get_future();
    std::thread owner([&] {
        const bool ok = RegisterHotKey(nullptr, 77, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, VK_F23);
        registered.set_value(ok);
        done.wait();
        if (ok) UnregisterHotKey(nullptr, 77);
    });
    const bool owned = registered.get_future().get();
    if (owned) {
        dr::GlobalHotkey hotkey;
        EXPECT_FALSE(hotkey.registerHotkey(78, "Ctrl+Alt+Shift+F23", false));
        EXPECT_FALSE(hotkey.isActive(78));
        EXPECT_TRUE(hotkey.lastError().contains("1409"));
    }
    release.set_value();
    owner.join();
    if (!owned) GTEST_SKIP() << "Test shortcut already owned by another application";
}

TEST(GlobalHotkeyTest, UnregisterReleasesShortcutAndFiltersOnlyOwnedIds)
{
    dr::GlobalHotkey hotkey;
    if (!hotkey.registerHotkey(79, "Ctrl+Alt+Shift+F24", false)) {
        GTEST_SKIP() << hotkey.lastError().toStdString();
    }
    EXPECT_TRUE(hotkey.isActive(79));
    EXPECT_FALSE(hotkey.registerHotkey(79, "Ctrl+Alt+Shift+F22", false));
    MSG message{};
    message.message = WM_HOTKEY;
    message.wParam = 79;
    qintptr result = -1;
    EXPECT_TRUE(hotkey.nativeEventFilter("windows_generic_MSG", &message, &result));
    EXPECT_EQ(result, 0);
    hotkey.unregisterAll();
    EXPECT_FALSE(hotkey.isActive(79));
    EXPECT_FALSE(hotkey.nativeEventFilter("windows_generic_MSG", &message, &result));
    EXPECT_TRUE(hotkey.registerHotkey(79, "Ctrl+Alt+Shift+F24", false));
}
