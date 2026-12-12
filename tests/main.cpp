#include "test_framework.hpp"
#include "tests.hpp"

#include <cstdio>

int main() {
    runVersionTests();
    runRenderTests();
    runPostPassTests();
    runSceneTests();
    runWorldStreamingTests();
    runTierProfileTests();
    runFrameRendererTests();
    runIoTests();
    runImageDecoderTests();
    runParticlesTests();
    runAnimTests();
    runProbesTests();
    runWaterTests();
    runWaterFlowTests();
    runFxPhysicsTests();
    runSsaoTests();
    runSsrTests();
    runBloomTests();
    runPickingTests();
    runSerializeTests();
    runTerrainLodTests();
    runVolumetricTests();
    runWetnessTests();
    runTonemapTests();
    runSurfaceLayersTests();
    runAtmosphereTests();
    runVegetationWindTests();
    runGpuCullingTests();
    runHairClothTests();
    runParallaxTests();
    runHbaoTests();
    runProceduralNoiseTests();
    runProceduralMcTests();
    runProceduralLsystemTests();
    runProceduralWfcTests();
    runProceduralVoronoiTests();
    runProceduralSdfTests();
    runProceduralCreatureTests();
    runProceduralCreaturegenTests();
    runCharacterTests();
    runProceduralWorldgenTests();
    runProceduralRoadgenTests();
    runProceduralClutterTests();
    runProceduralLifegenTests();
    runProceduralHouseTests();
    runProceduralCitygenTests();
    runProceduralPlantTests();
    runMcpTests();
    runSolidShapesTests();
    runSpawnTests();
    runProceduralVegetationTests();
    runWeatherTests();
    runUiTests();
    runUiWindowInputTests();
    runUiTreeViewTests();
    runUiI18nTests();
    runUiContainersTests();
    runUiMenuTextAreaTests();
    runEditorDocumentTests();
    runLightClustersTests();
    runTemporalTests();
    runEditorTransformMathTests();
    runProfilerTests();
    runGpuAssetsTests();
    runSimFieldsTests();
    runCommandTests();
    runSceneCommandTests();
    runSceneEditorTests();
    runTerrainCommandTests();
    runGpuResourceTests();
    runShaderLibraryTests();
    runMaterialBlockTests();
    runSceneRuntimeTests();
    runAssetDatabaseTests();
    runInstanceBatchTests();
    runWorldSimulationTests();
    runProceduralLandmarkTests();
    runMathDeterministicTests();
    runWorldgenDeterminismTests();
    std::fprintf(stderr, "fuhglgraphics_tests: %d checks, %d failures\n",
                 fuhglgraphicstest::checks(), fuhglgraphicstest::failures());
    return fuhglgraphicstest::failures() == 0 ? 0 : 1;
}
