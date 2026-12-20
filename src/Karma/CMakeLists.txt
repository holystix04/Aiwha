add_library(Karma STATIC
    Src/McdBatch.cpp
    Src/McdConvex.cpp
    Src/McdConvexMesh.cpp
    Src/McdFrame.cpp
    Src/McdModel.cpp
    Src/McdSpace.cpp
    Src/McdTypes.cpp
    Src/MdtBody.cpp
    Src/MdtConstraint.cpp
    Src/MdtKea.cpp
    Src/MdtWorld.cpp
    Src/MeAssetInstance.cpp
    Src/MeAssetDB.cpp
    Src/MeAssetDBXML.cpp
    Src/MeDict.cpp
    Src/MeFAsset.cpp
    Src/MeMath.cpp
    Src/MeMemory.cpp
    Src/MeMessage.cpp
    Src/MeXML.cpp
    Src/MstBridge.cpp
    Src/Qhull.cpp
    Src/QhullGeom.cpp
    Src/QhullGeom2.cpp
    Src/QhullGlobal.cpp
    Src/QhullIo.cpp
    Src/QhullMem.cpp
    Src/QhullMerge.cpp
    Src/QhullPoly.cpp
    Src/QhullPoly2.cpp
    Src/QhullSet.cpp
    Src/QhullStat.cpp
    Src/QhullUser.cpp
)
target_include_directories(Karma PUBLIC Inc)
target_link_libraries(Karma PUBLIC Core)
if(VITA)
    # the solver's dense float loops only go to neon when gcc may ignore ieee details; collision and qhull keep exact maths
    set_source_files_properties(Src/MdtBody.cpp Src/MdtConstraint.cpp Src/MdtKea.cpp Src/MdtWorld.cpp Src/MeMath.cpp
        PROPERTIES COMPILE_OPTIONS "-funsafe-math-optimizations")
endif()
