add_library(alia_dom_platform STATIC
    src/driver.cpp)
target_include_directories(alia_dom_platform PUBLIC
    include)
target_link_libraries(alia_dom_platform PUBLIC
    alia_core)
