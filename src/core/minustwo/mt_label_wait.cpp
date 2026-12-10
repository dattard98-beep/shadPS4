// SPDX-FileCopyrightText: Copyright 2026 Minus Two contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/godzilla/label_wait.h"
#include "mt_label_wait.h"

namespace MtLabelWait {
void Written(const void*, std::size_t) {
    Core::Godzilla::LabelWait::NotifyGpuWrite();
}
} // namespace MtLabelWait
