/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "guilib/GUIListItem.h"
#include "interfaces/info/InfoBool.h"

#include <gtest/gtest.h>

using namespace INFO;

namespace
{
class CTestInfoBool : public InfoBool
{
public:
  explicit CTestInfoBool(unsigned int& refreshCounter) : InfoBool("test", 0, refreshCounter)
  {
    m_listItemDependent = true;
  }

  void Update(int contextWindow, const CGUIListItem* item) override { m_value = (item != nullptr); }
};
} // namespace

TEST(TestInfoBool, ItemEvaluationDoesNotPoisonCachedValue)
{
  unsigned int refreshCounter = 1;
  CTestInfoBool info(refreshCounter);

  EXPECT_FALSE(info.Get(0));

  const CGUIListItem item;
  EXPECT_TRUE(info.Get(0, &item));
  EXPECT_FALSE(info.Get(0));
}
