# OpenSSL
find_package(OpenSSL REQUIRED)
nexusforce_link_module(Network PRIVATE OpenSSL::SSL OpenSSL::Crypto)
nexusforce_define_both(PUBLIC NEFORCE_SUPPORT_OPENSSL)
message(STATUS "OpenSSL linked successfully")
