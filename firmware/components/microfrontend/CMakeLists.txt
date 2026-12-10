# TensorFlow's micro audio front end (log-mel features), exactly as
# microWakeWord trains with it: from pymicro-features 2.0.2 (PyPI sdist
# sha256 0d0bed78...c727). Used only by the "Hey Puffs" wake word.
set(L tensorflow/lite/experimental/microfrontend/lib)
idf_component_register(
    SRCS ${L}/kiss_fft_int16.cc ${L}/fft.cc ${L}/fft_util.cc ${L}/filterbank.cc ${L}/filterbank_util.cc
         ${L}/frontend.cc ${L}/frontend_util.cc ${L}/log_lut.cc ${L}/log_scale.cc ${L}/log_scale_util.cc
         ${L}/noise_reduction.cc ${L}/noise_reduction_util.cc ${L}/pcan_gain_control.cc
         ${L}/pcan_gain_control_util.cc ${L}/window.cc ${L}/window_util.cc
    INCLUDE_DIRS "." "kissfft")
target_compile_options(${COMPONENT_LIB} PRIVATE -DFIXED_POINT=16 -Wno-error -Wno-unused-variable)
