# SPDX-License-Identifier: MIT
# Unit "services": the module interface package of CH02 2.4. Declarations only, no code to compile:
#
#   src/core/services.hpp          IRecordSink, IPredictService, IPluginRngFactory, IEventSink, IEvalTap and the
#                                  record views (sim_core, CH02 2.4.4)
#   src/core/oracle_access.hpp     IOracleAccess (sim_core, CH02 2.3.3)
#   src/control/control_api.hpp    ITracker, ITrackManager, IHostJobSink, IDispatchHook, IHookSink, IResourceManager,
#                                  IPluginHost, LookExec (sim_control, CH02 2.4.3)
#   src/eval/evaluator_api.hpp     IEvaluator, IEvalReadView, RunEvalSummary (sim_eval, CH02 2.4.4)
#   src/eval/rt_metrics.hpp        rt_metrics and its argument types (sim_eval, CH11 11.8)
#   src/log/log_api.hpp            ILogSink, RunStatus, LogLevel, ManifestView, FinalResult (sim_log, CH02 2.4.4)
#
# The kernel unit holds the other shared headers (engine.hpp, engine_read_view.hpp, errors.hpp, failure.hpp,
# messages.hpp, event_queue.hpp). The world interfaces ITargetSim and IRadarSensor are declared by the units targets
# and radar (src/world/target/target_api.hpp, src/world/radar/sensor_api.hpp).
#
#   pu_services          INTERFACE library: include path and the units whose code the headers' users link
#   pu_services_tests    Catch2: a fake implementation of every interface wired through one engine run
#                        (tests/unit/services/fakes.hpp), header self-containment and the source checks of
#                        CH02 2.3.1 / Algorithm 2.2 on the new headers
#
# The headers include header-only parts of the units num, geo, records, targets and radar; none of those units is a
# link dependency. Configure with -Units "base;kernel;services".
pilot_unit(services
  TESTS
    tests/unit/services/test_wiring.cpp
    tests/unit/services/test_headers.cpp
    tests/unit/services/test_plugin_api_members.cpp
    tests/unit/services/include_services.cpp
    tests/unit/services/include_oracle_access.cpp
    tests/unit/services/include_engine_read_view.cpp
    tests/unit/services/include_control_api.cpp
    tests/unit/services/include_evaluator_api.cpp
    tests/unit/services/include_rt_metrics.cpp
    tests/unit/services/include_log_api.cpp
  DEPS base kernel)
target_include_directories(pu_services_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
