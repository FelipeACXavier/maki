# ----------------------------------
# Flags
DOCKER=0
DOCS=0
CLEAN=0
LIST_TARGETS=0
BUILD_TARGET=""
BUILD_TYPE="Debug"
BUILD_TYPE_DIR="debug"
TARGET_BUILD="linux"
TARGET="linux"
CURR_DIR=`pwd`
SOURCE_DIR=$CURR_DIR
# Use QT version from the single source of truth file
QT_VERSION="$(tr -d ' \n' < $CURR_DIR/.qt-version)"
PREFIX_PATH="$HOME/Qt/$QT_VERSION/gcc_64"
EXTRA_ARGS=""
BUILD_TESTING="ON"
CPPCHECK="OFF"
MAKI_PEDANTIC="OFF"
MAKI_WARNINGS_AS_ERRORS="OFF"
MAKI_VERBOSE_DIAGNOSTICS="OFF"
MAKI_ROS_DISTRO="humble"
MAKI_TEST=0
MAKI_TEST_FILTER="*"
NO_COLOR=0

# Helpers and arg parsing
function printHelp()
{
  echo "Usage:"
  echo "  $1"
  echo ""
  echo " General flags:"
  echo ""
  echo "    --release           | Create release"
  echo "    --prefix            | CMake QT install prefix. Default: ${PREFIX_PATH}"
  echo "    --clean             | Clean the build directory"
  echo "    --list              | List available targets"
  echo "    --docs              | Build docs"
  echo "    --target            | Build specific target"
  echo "    --no-test           | Do not build the tests"
  echo "    --no-color          | Gobble ANSI colors"
  echo ""
  echo " Compilation warnings and errors:"
  echo ""
  echo "    --clang             | Use clang compiler"
  echo "    --check             | Enable cppcheck"
  echo "    --pedantic          | Enable all warnings. It also enables cppcheck"
  echo "    --picky             | Makes compile warnings into errors"
  echo "    --verbose           | Makes compiler messages a bit cleaner"
  echo ""
  echo " Docker related flags:"
  echo ""
  echo "    --docker            | Build in the docker folder"
  echo "    --ros               | Set the ROS distro: humble, jazzy, etc. Default: ${MAKI_ROS_DISTRO}"
  echo ""
  echo " Testing:"
  echo "    --test              | Enable the test mode"
  echo "    --list              | List the available tests"
  echo "    -f --filter         | Filter the tests to run"
  echo ""
  echo " Niceties for local development:"
  echo ""
  echo "    --local-qt          | Path to the local Qt installation"
  echo "    --local-project     | Path to the local project"
  echo ""
}

function run_command()
{
  if [ "$NO_COLOR" -eq 1 ]; then
    (
      set -o pipefail
      "$@" 2>&1 | LC_ALL=C sed -u -E 's|\x1B\[[0-?]*[ -/]*[@-~]||g'
    )
  else
    "$@"
  fi
}

while [[ $# -gt 0 ]]; do
  key="$1"
  case $key in
      --local-qt)
      LOCAL_QT_PATH="$2"
      shift
      shift
      ;;
      --local-project)
      LOCAL_PROJECT_PATH="$2"
      shift
      shift
      ;;
      --clean)
      CLEAN=1
      shift
      ;;
      --test)
      MAKI_TEST=1
      shift
      ;;
      --filter|-f)
      MAKI_TEST_FILTER="$2"
      shift
      shift
      ;;
      --docs)
      DOCS=1
      shift
      ;;
      --no-test|--no-tests)
      BUILD_TESTING="OFF"
      shift
      ;;
      --no-color)
      NO_COLOR=1
      shift
      ;;
      --check)
      CPPCHECK="ON"
      shift
      ;;
      --pedantic)
      MAKI_PEDANTIC="ON"
      shift
      ;;
      --picky)
      MAKI_WARNINGS_AS_ERRORS="ON"
      shift
      ;;
      --verbose)
      MAKI_VERBOSE_DIAGNOSTICS="ON"
      shift
      ;;
      --clang)
      CC=clang
      CXX=clang++
      TARGET_BUILD="clang"
      shift
      ;;
      --ros)
      MAKI_ROS_DISTRO="$2"
      shift
      shift
      ;;
      --docker)
      DOCKER=1
      TARGET_BUILD="docker"
      shift
      ;;
      --list)
      LIST_TARGETS=1
      shift
      ;;
      --target)
      BUILD_TARGET=$2
      shift
      shift
      ;;
      --release)
      BUILD_TYPE="Release"
      BUILD_TYPE_DIR="release"
      shift
      ;;
      --prefix)
      PREFIX_PATH="$2"
      shift
      shift
      ;;
      --help|-h)
      printHelp $0
      exit 0
      ;;
      *)
      EXTRA_ARGS="${EXTRA_ARGS} $1"
      shift
      ;;
  esac
done

BUILD_PATH="$SOURCE_DIR/build/$TARGET_BUILD/$BUILD_TYPE_DIR"
INSTALL_PREFIX="$SOURCE_DIR/release/$TARGET_BUILD"
EXTRA_ARGS="${EXTRA_ARGS} \
           -DBUILD_TESTING=${BUILD_TESTING} \
           -DMAKI_BUILD_TESTS=${BUILD_TESTING} \
           -DMAKI_ENABLE_CPPCHECK=${CPPCHECK} \
           -DMAKI_PEDANTIC=${MAKI_PEDANTIC} \
           -DMAKI_WARNINGS_AS_ERRORS=${MAKI_WARNINGS_AS_ERRORS} \
           -DMAKI_VERBOSE_DIAGNOSTICS=${MAKI_VERBOSE_DIAGNOSTICS}"

# Run the check command
if [[ "$CPPCHECK" == "ON" ]]; then
  BUILD_TARGET="cppcheck-maki"
fi

# Let's add those beautiful docker specific commands
if [ $DOCKER -eq 1 ]; then
  # GitHub Actions and other non-interactive shells may not source ~/.bashrc, so explicitly initialise the ROS environment.
  if [ -f "/opt/ros/${MAKI_ROS_DISTRO}/setup.bash" ]; then
    echo "Sourcing ROS ${MAKI_ROS_DISTRO} environment"
    source "/opt/ros/${MAKI_ROS_DISTRO}/setup.bash"
  else
    echo "ERROR: ROS setup script '/opt/ros/${MAKI_ROS_DISTRO}/setup.bash' not found."
    exit 1
  fi

  
  export QT_QPA_PLATFORM=offscreen
  # We need to explictly set the compiler when building in the docker container
  EXTRA_ARGS="${EXTRA_ARGS} -DCMAKE_C_COMPILER=gcc-13 -DCMAKE_CXX_COMPILER=g++-13"
fi

echo "--------------------------------------"
echo "Running with:"
echo "  CURR_DIR: ${CURR_DIR}"
echo "  QT_VERSION: ${QT_VERSION}"
echo "  BUILD_TYPE: ${BUILD_TYPE}"
echo "  TARGET: ${TARGET}"
echo "  BUILD_PATH: ${BUILD_PATH}"
echo "  PREFIX_PATH: ${PREFIX_PATH}"
echo "  INSTALL_PREFIX: ${INSTALL_PREFIX}"
echo "  Extra args: ${EXTRA_ARGS}"
echo "--------------------------------------"

# ----------------------------------
# Main
if [ $CLEAN -eq 1 ]; then
  echo "Cleaning $BUILD_PATH"
  echo "Cleaning $INSTALL_PREFIX"
  rm -rf $BUILD_PATH
  rm -rf $INSTALL_PREFIX
elif [ $MAKI_TEST -eq 1 ]; then
  echo "Running tests with filter: $MAKI_TEST_FILTER"
  TEST_COMMAND="QT_QPA_PLATFORM=offscreen $BUILD_PATH/app/tests/unit_tests/maki_unit_tests"
  
  if [ $LIST_TARGETS -eq 1 ]; then
    eval $TEST_COMMAND --gtest_list_tests
  else
    eval $TEST_COMMAND --gtest_filter="$MAKI_TEST_FILTER"
  fi
elif [ $LIST_TARGETS -eq 1 ]; then
  echo "Listing targets"
  cmake --build "$BUILD_PATH" -j 4 --target help
else
  run_command cmake -S "$SOURCE_DIR" -B "$BUILD_PATH"\
    -DDEPLOY_TARGET="$TARGET" \
    -DCMAKE_PREFIX_PATH="$PREFIX_PATH" \
    -DCMAKE_INSTALL_PREFIX="$INSTALL_PREFIX" \
    -DLOCAL_QT_PATH="$LOCAL_QT_PATH" \
    -DLOCAL_PROJECT_PATH="$LOCAL_PROJECT_PATH" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DVTK_DIR="$HOME/Programs/vtk/release/lib/cmake/vtk-9.7" \
    $EXTRA_ARGS

  if [ $DOCS -eq 1 ]; then
    run_command cmake --build "$BUILD_PATH" -j 4 --target docs
  elif [ "$BUILD_TYPE" == "Release" ]; then
    run_command cmake --build "$BUILD_PATH" -j 4 --target deploy-linux
  elif [ "$BUILD_TARGET" != "" ]; then
    run_command cmake --build "$BUILD_PATH" -j 4 --target "$BUILD_TARGET"
  else
    run_command cmake --build "$BUILD_PATH" -j 4
  fi
fi
