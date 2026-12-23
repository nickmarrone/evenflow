// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <evenflow/engine/project.hpp>
#include <evenflow/engine/project_file.hpp>

namespace evenflow::test {

// The Project as it is once written to its file and read again.
[[nodiscard]] inline engine::Project reopened(const engine::Project& project)
{
    return engine::read_project_document(engine::project_document(project), project.folder());
}

} // namespace evenflow::test
