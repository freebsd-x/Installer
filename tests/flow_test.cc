#include "../src/flow.h"
#include <gtest/gtest.h>
using namespace installer;

TEST(InstallerFlow, NoWayBackOnceItInstalls) {
    Page p = Page::Start;
    for (size_t i = 1; i < kPages.size(); ++i) p = next(p);
    EXPECT_EQ(p, Page::Done);
    EXPECT_EQ(back(Page::Installing), Page::Installing);
    EXPECT_EQ(back(Page::Done), Page::Done);
    EXPECT_EQ(back(Page::Start), Page::Start);
    EXPECT_EQ(back(Page::Check), Page::Zone);
    EXPECT_EQ(stepOf(Page::Check), kSteps);
    EXPECT_EQ(stepOf(Page::Installing), 0);
    for (const Page q : kPages) EXPECT_STRNE(titleOf(q), "");
}
TEST(InstallerFlow, SizesAsOnTheBox) {
    EXPECT_EQ(sizeShown(256'060'514'304), "256 GB");
    EXPECT_EQ(sizeShown(1'000'204'886'016), "1 TB");
    EXPECT_EQ(sizeShown(1'500'301'910'016), "1.5 TB");
    EXPECT_EQ(sizeShown(4'000'787'030'016), "4 TB");
    EXPECT_EQ(sizeShown(8'004'304'896), "8 GB");
    EXPECT_EQ(sizeShown(7'751'073'792), "7.8 GB");
    EXPECT_EQ(sizeShown(999'900'000'000), "1 TB");
}
TEST(InstallerFlow, Names) {
    EXPECT_EQ(loginFrom("Sam Lee"), "sam");
    EXPECT_EQ(loginFrom("  J. Doe"), "j");
    EXPECT_EQ(loginFrom("이샘"), "");
    EXPECT_EQ(loginFrom("4Sam2 x"), "sam2");
    for (const char* s : {"sam", "a", "sam_2", "s-l"}) EXPECT_STREQ(loginWrong(s), "") << s;
    for (const char* s : {"", "Sam", "1a", "root", "a b", "a;b", "wheel", "이샘"}) EXPECT_STRNE(loginWrong(s), "") << s;
    EXPECT_STRNE(loginWrong(std::string(33, 'a')), "");
    EXPECT_STREQ(fullNameWrong("이샘"), "");
    EXPECT_STRNE(fullNameWrong("a:b"), "");
    for (const char* s : {"freebsd-x", "PC2"}) EXPECT_STREQ(hostnameWrong(s), "") << s;
    for (const char* s : {"", "-a", "a-", "a.b", "a b", "a\"b"}) EXPECT_STRNE(hostnameWrong(s), "") << s;
}
TEST(InstallerFlow, Passwords) {
    EXPECT_STREQ(passwordWrong("correct horse", "correct horse"), "");
    EXPECT_STRNE(passwordWrong("", ""), "");
    EXPECT_STRNE(passwordWrong("short", "short"), "");
    EXPECT_STRNE(passwordWrong("correct horse", "correct hors"), "");
    EXPECT_STRNE(passwordWrong("correct\nhorse", "correct\nhorse"), "");
}

TEST(InstallerFlow, TheDisksPassword) {
    EXPECT_STREQ(diskPasswordWrong("correct horse", "correct horse"), "");
    EXPECT_STRNE(diskPasswordWrong("", ""), "");
    EXPECT_STRNE(diskPasswordWrong("short", "short"), "");
    EXPECT_STRNE(diskPasswordWrong("correct horse", "correct hors"), "");
    EXPECT_STRNE(diskPasswordWrong("비밀번호", "비밀번호"), "");       // (there's no Korean to type then)
    EXPECT_TRUE(likeUs("us", "") && likeUs("kr", ""));
    EXPECT_FALSE(likeUs("us", "dvorak") || likeUs("fr", "") || likeUs("gb", ""));
}

// The time zone the page begins with: the language's country's, where that is one zone.
TEST(InstallerFlow, TheZoneThatGoesWithTheLanguage) {
    EXPECT_STREQ(zoneFor("ko_KR.UTF-8"), "Asia/Seoul");
    EXPECT_STREQ(zoneFor("ja_JP.UTF-8"), "Asia/Tokyo");
    EXPECT_STREQ(zoneFor("de_DE"), "Europe/Berlin");
    for (const char* none : {"en_US.UTF-8", "ru_RU.UTF-8", "ko", "", "C", "ko_", "ko_K"}) EXPECT_STREQ(zoneFor(none), "") << none;
}
