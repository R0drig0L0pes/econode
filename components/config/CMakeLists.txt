idf_component_register(SRCS "config.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES storage)
# cJSON comes from the component manager, see idf_component.yml in this directory.
