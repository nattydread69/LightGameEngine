# Headless unit tests: no GPU, window or Vulkan installation required.
function(lge_add_test_suite name)
	add_executable(${name} TestMain.cpp ${ARGN})
	target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_link_libraries(${name} PRIVATE LightGame::Engine LightGame::RendererNull)
	lge_configure_target(${name})
	add_test(NAME ${name} COMMAND ${name})
	set_tests_properties(${name} PROPERTIES LABELS "unit;headless")
endfunction()

lge_add_test_suite(CoreTests CoreTests.cpp)
lge_add_test_suite(CrashReporterTests CrashReporterTests.cpp)
lge_add_test_suite(JsonTests JsonTests.cpp)
lge_add_test_suite(EcsTests EcsTests.cpp)
lge_add_test_suite(InputTests InputTests.cpp)
lge_add_test_suite(PhysicsTests PhysicsTests.cpp)
lge_add_test_suite(SceneTests SceneTests.cpp)
lge_add_test_suite(RenderingTests RenderingTests.cpp)
lge_add_test_suite(EngineTests EngineTests.cpp)

if(TARGET LightGame::Desktop)
	add_executable(DesktopBridgeTests DesktopBridgeTests.cpp)
	target_link_libraries(DesktopBridgeTests PRIVATE LightGame::Desktop)
	lge_configure_target(DesktopBridgeTests)
	add_test(NAME DesktopBridgeTests COMMAND DesktopBridgeTests)
	set_tests_properties(DesktopBridgeTests PROPERTIES LABELS "headless;integration")
	add_executable(FeedbackConfigTests FeedbackConfigTests.cpp)
	target_link_libraries(FeedbackConfigTests PRIVATE LightGame::Desktop)
	lge_configure_target(FeedbackConfigTests)
	add_test(NAME FeedbackConfigTests COMMAND FeedbackConfigTests)
	set_tests_properties(FeedbackConfigTests PROPERTIES LABELS "headless;unit")
endif()

# Guards the layering rule: no engine header outside backends/Vulkan may mention Vulkan,
# GLFW or LightVulkanGraphics.
add_test(NAME ArchitectureNoVulkanInEngineHeaders
	COMMAND ${CMAKE_COMMAND}
		-DSCAN_DIRS=${PROJECT_SOURCE_DIR}/include$<SEMICOLON>${PROJECT_SOURCE_DIR}/src$<SEMICOLON>${PROJECT_SOURCE_DIR}/backends/Null$<SEMICOLON>${PROJECT_SOURCE_DIR}/backends/Vulkan/include
		-P ${CMAKE_CURRENT_SOURCE_DIR}/CheckNoVulkan.cmake)
set_tests_properties(ArchitectureNoVulkanInEngineHeaders PROPERTIES LABELS "unit;headless;architecture")

if(TARGET RobotArenaGame)
	lge_add_test_suite(RobotArenaHeadlessTests RobotArenaHeadlessTests.cpp)
	target_link_libraries(RobotArenaHeadlessTests PRIVATE RobotArenaGame)
endif()

# Requires a display and a Vulkan-capable device, so it is labelled separately and
# excluded by the default test preset. Run with: ctest --test-dir build -L vulkan
if(TARGET BasicScene AND TARGET SpriteDemo)
	add_test(NAME VulkanSmokeBasicScene COMMAND BasicScene --frames 90 --screenshot ${CMAKE_CURRENT_BINARY_DIR}/BasicScene.png)
	add_test(NAME VulkanSmokeRobotArena COMMAND RobotArena --frames 90 --autopilot --screenshot ${CMAKE_CURRENT_BINARY_DIR}/RobotArena.png)
	add_test(NAME VulkanSmokeSpriteDemo COMMAND SpriteDemo --frames 90 --screenshot ${CMAKE_CURRENT_BINARY_DIR}/SpriteDemo.png)
	add_test(NAME VulkanSmokeBasicWindow COMMAND BasicWindow --frames 60)
	set_tests_properties(VulkanSmokeBasicScene VulkanSmokeSpriteDemo VulkanSmokeRobotArena VulkanSmokeBasicWindow PROPERTIES LABELS "vulkan;integration" TIMEOUT 60)
endif()

# Pixel checks of the Vulkan backend (display and device needed, as above). Its test shaders are compiled with glslc when there is one.
find_program(LGE_GLSLC glslc HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin")
if(TARGET LightGame::RendererVulkan AND LGE_GLSLC)
	set(_lge_spv "")
	foreach(stage vert frag)
		set(output "${CMAKE_CURRENT_BINARY_DIR}/app_shader.${stage}.spv")
		add_custom_command(OUTPUT "${output}"
			COMMAND ${LGE_GLSLC} -fshader-stage=${stage} -o "${output}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/app_shader.${stage}"
			DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/app_shader.${stage}" VERBATIM)
		list(APPEND _lge_spv "${output}")
	endforeach()
	add_custom_target(LgeTestShaders DEPENDS ${_lge_spv})
	add_executable(VulkanRenderingTests VulkanRenderingTests.cpp)
	target_link_libraries(VulkanRenderingTests PRIVATE LightGame::RendererVulkan LightVulkanGraphics::LightVulkanGraphics)
	lge_configure_target(VulkanRenderingTests)
	get_target_property(_lge_lvg_includes LightVulkanGraphics::LightVulkanGraphics INTERFACE_INCLUDE_DIRECTORIES)
	if(_lge_lvg_includes)
		target_include_directories(VulkanRenderingTests SYSTEM PRIVATE ${_lge_lvg_includes})
	endif()
	add_dependencies(VulkanRenderingTests LgeTestShaders)
	add_test(NAME VulkanRendering COMMAND VulkanRenderingTests "${CMAKE_CURRENT_BINARY_DIR}/vulkan-rendering" ${_lge_spv})
	set_tests_properties(VulkanRendering PROPERTIES LABELS "vulkan;integration" TIMEOUT 60 SKIP_RETURN_CODE 77)
endif()
