# Unit tests: one executable per module, plain C, no framework (see test_util.h).
#
# xmsg_add_test(name) builds extras/tests/test_<name>.c against the library with the house
# warnings, and registers it with CTest. The PASS_REGULAR_EXPRESSION makes a test that dies before
# its verdict line count as a failure even when the exit code is lost.
#
# Integration tests (label "integration") talk to a running nd100x and SKIP (exit code 2) when the
# environment variable ND100X_HDLC_HOST is not set, so a plain `ctest` is always runnable.

# The peer-to-peer test transport (in-memory pair with faults, loopback TCP). Test code, so it
# may use the C library freely; it still builds with the house warnings.
add_library(xmsg_testpair STATIC pair/test_pair.c)
target_include_directories(xmsg_testpair PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(xmsg_testpair PUBLIC xmsg::xmsg PRIVATE house_warnings)
if(WIN32)
    target_link_libraries(xmsg_testpair PUBLIC ws2_32)
endif()

function(xmsg_add_test name)
    add_executable(test_${name} test_${name}.c)
    target_link_libraries(test_${name} PRIVATE xmsg::xmsg xmsg_testpair house_warnings)
    target_include_directories(test_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME ${name} COMMAND test_${name})
    set_tests_properties(${name} PROPERTIES PASS_REGULAR_EXPRESSION "TB_RESULT: PASS")
endfunction()

function(xmsg_add_integration_test name)
    add_executable(test_${name} integration/test_${name}.c)
    target_link_libraries(test_${name} PRIVATE xmsg::xmsg xmsg_testpair house_warnings)
    target_include_directories(test_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME ${name} COMMAND test_${name})
    set_tests_properties(${name} PROPERTIES
        PASS_REGULAR_EXPRESSION "TB_RESULT: PASS"
        SKIP_RETURN_CODE 2
        LABELS integration)
endfunction()

xmsg_add_test(smoke)
xmsg_add_test(log)
xmsg_add_test(pair_hdlc)
xmsg_add_test(lapb)
xmsg_add_test(link_ndeth)
xmsg_add_test(pair_lapb)
xmsg_add_test(sintran_hdr)
xmsg_add_test(xmsg_dg)
xmsg_add_test(xmsg_flags1)
xmsg_add_test(xmsg_frag)
xmsg_add_test(pair_node)
xmsg_add_test(xrout_route)
xmsg_add_test(pair_route)
xmsg_add_test(xrout_name)
xmsg_add_test(xmsg_tables)
xmsg_add_test(xmsg_pool)
xmsg_add_test(pair_names)
xmsg_add_test(tad_asker)
xmsg_add_test(tad_responder)
xmsg_add_test(term)
xmsg_add_test(auth)
xmsg_add_test(cli)
xmsg_add_test(console)
xmsg_add_test(console_tad)
if(TARGET xmsg::tcp)
    xmsg_add_test(tcp)
    target_link_libraries(test_tcp PRIVATE xmsg::tcp)
    xmsg_add_test(reth)
    target_link_libraries(test_reth PRIVATE xmsg::tcp)
    xmsg_add_integration_test(nd100x_eth)
    target_link_libraries(test_nd100x_eth PRIVATE xmsg::tcp)
endif()
if(TARGET xmsg::pcap)
    xmsg_add_test(pcap)
    target_link_libraries(test_pcap PRIVATE xmsg::pcap)
endif()
if(TARGET cosmos::cosmos)
    xmsg_add_test(cosmos_fa)
    target_link_libraries(test_cosmos_fa PRIVATE cosmos::cosmos)
    if(TARGET xmsg::tcp)
        # Reads over HDLC, or with ND100X_ETH_HOST over the ND Ethernet link (RETH, xmsg::tcp).
        # ND100X_PCAP_FILE writes a capture of the node's link (xmsg::pcap).
        if(TARGET xmsg::pcap)
            xmsg_add_integration_test(nd100x_fa)
            target_link_libraries(test_nd100x_fa PRIVATE cosmos::cosmos xmsg::tcp xmsg::pcap)
        endif()
    endif()
endif()
# The file server, linked WITHOUT libxmsg: the test also proves it needs only cosmos::common.
if(TARGET cosmos::server)
    add_executable(test_cosmos_server test_cosmos_server.c)
    target_link_libraries(test_cosmos_server PRIVATE cosmos::server house_warnings)
    target_include_directories(test_cosmos_server PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME cosmos_server COMMAND test_cosmos_server)
    set_tests_properties(cosmos_server PROPERTIES PASS_REGULAR_EXPRESSION "TB_RESULT: PASS")
endif()
# Our file client against our file server, two libxmsg nodes on the in-memory pair.
if(TARGET cosmos::server_xmsg AND TARGET cosmos::client)
    xmsg_add_test(cosmos_loop)
    target_link_libraries(test_cosmos_loop PRIVATE cosmos::client cosmos::server_xmsg)
    # Our server with a real SINTRAN as the client (design step 4); skipped unless asked for.
    xmsg_add_integration_test(nd100x_fa_server)
    target_link_libraries(test_nd100x_fa_server PRIVATE cosmos::server_xmsg)
endif()
xmsg_add_integration_test(nd100x_lapb)
xmsg_add_integration_test(nd100x_tad)
