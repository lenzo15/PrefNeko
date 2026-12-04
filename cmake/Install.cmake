# Explicit allowlist: do not distribute tests, fake ADB, build caches, or local backups.
install(TARGETS PrefNeko PrefNekoUI RUNTIME DESTINATION . COMPONENT Runtime)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/tools/android" DESTINATION tools COMPONENT Runtime)
install(FILES
    "${PROJECT_SOURCE_DIR}/scripts/start.cmd"
    "${PROJECT_SOURCE_DIR}/scripts/start-ui.cmd"
    "${PROJECT_SOURCE_DIR}/README.md"
    "${PROJECT_SOURCE_DIR}/README.en.md"
    "${PROJECT_SOURCE_DIR}/LICENSE"
    "${PROJECT_SOURCE_DIR}/CONTRIBUTING.md"
    "${PROJECT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    DESTINATION . COMPONENT Runtime)
install(FILES "${PROJECT_SOURCE_DIR}/resources/windows/prefneko.svg"
    DESTINATION resources/windows COMPONENT Runtime)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs/" DESTINATION docs COMPONENT Runtime
    FILES_MATCHING PATTERN "*.md")
install(FILES "${PROJECT_SOURCE_DIR}/third_party/libGPUCounters/LICENSE.md"
    DESTINATION licenses/libGPUCounters COMPONENT Runtime)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/libGPUCounters/backend/LICENSE.md"
    DESTINATION licenses/libGPUCounters/backend COMPONENT Runtime)
install(FILES "${PROJECT_SOURCE_DIR}/third_party/libGPUCounters/UPSTREAM.md"
    DESTINATION licenses/libGPUCounters COMPONENT Runtime)
