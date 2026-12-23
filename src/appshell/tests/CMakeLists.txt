# SPDX-License-Identifier: GPL-3.0-only

set(MODULE_TEST appshell_tests)

set(MODULE_TEST_SRC
    ${CMAKE_CURRENT_LIST_DIR}/../internal/startupscenario.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../internal/startupscenario.h
    ${CMAKE_CURRENT_LIST_DIR}/../../project/internal/sessionrecovery.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../../project/internal/sessionrecovery.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/appshellconfigurationmock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/multiwindowsprovidermock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/projectautosavermock.h
    ${CMAKE_CURRENT_LIST_DIR}/mocks/sessionsmanagermock.h
    ${CMAKE_CURRENT_LIST_DIR}/startupscenario_tests.cpp
)

set(MODULE_TEST_INCLUDE ${CMAKE_CURRENT_LIST_DIR}/..)
set(MODULE_TEST_DATA_ROOT ${CMAKE_CURRENT_LIST_DIR})

include(SetupGTest)
