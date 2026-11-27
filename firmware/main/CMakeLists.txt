idf_component_register(
    SRCS "main.c" "audio.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_timer
    EMBED_FILES
        "audio/auth.pcm"
        "audio/alert_intro.pcm"
        "audio/alarm_loop.pcm"
        "audio/escalation.pcm"
        "audio/reset.pcm"
        "audio/boot.pcm"
)
