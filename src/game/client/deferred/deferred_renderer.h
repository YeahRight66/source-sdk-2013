#ifndef DEFERRED_RENDERER_H
#define DEFERRED_RENDERER_H

#ifdef _WIN32
#pragma once
#endif

class CViewSetup;

bool DeferredRendering_BeginGBuffer( const CViewSetup &view, int viewID );
void DeferredRendering_EndGBufferAndComposite( const CViewSetup &view );
void DeferredRendering_Shutdown();

#endif // DEFERRED_RENDERER_H
