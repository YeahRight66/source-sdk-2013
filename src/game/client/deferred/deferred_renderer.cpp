#include "cbase.h"
#include "deferred/deferred_renderer.h"

#include "materialsystem/itexture.h"
#include "materialsystem/imaterial.h"
#include "materialsystem/imaterialvar.h"
#include "materialsystem/MaterialSystemUtil.h"
#include "materialsystem/imaterialsystemhardwareconfig.h"
#include "KeyValues.h"
#include "renderparm.h"
#include "viewrender.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static ConVar r_deferred( "r_deferred", "0", FCVAR_ARCHIVE, "Enables the experimental deferred opaque pass." );
static ConVar r_deferred_debug( "r_deferred_debug", "0", FCVAR_CHEAT, "Deferred output: 0 lit, 1 albedo, 2 normals, 3 position, 4 indirect." );
static ConVar r_deferred_lightdir( "r_deferred_lightdir", "-0.35 -0.45 -0.82", FCVAR_CHEAT, "World-space deferred directional light direction." );
static ConVar r_deferred_lightcolor( "r_deferred_lightcolor", "1.0 0.95 0.85", FCVAR_CHEAT, "Deferred directional light color." );
static ConVar r_deferred_ambient( "r_deferred_ambient", "0.035 0.04 0.05", FCVAR_CHEAT, "Deferred ambient floor color." );

static CTextureReference s_DeferredAlbedo;
static CTextureReference s_DeferredNormal;
static CTextureReference s_DeferredPosition;
static CTextureReference s_DeferredIndirect;
static CMaterialReference s_DeferredCombine;

static bool ParseVectorConVar( const ConVar &convar, const Vector &fallback, Vector &out )
{
	if ( sscanf( convar.GetString(), "%f %f %f", &out.x, &out.y, &out.z ) == 3 )
		return true;

	out = fallback;
	return false;
}

static bool EnsureDeferredTargets()
{
	if ( s_DeferredAlbedo && s_DeferredNormal && s_DeferredPosition && s_DeferredIndirect && s_DeferredCombine.IsValid() )
		return true;

	if ( !materials || !g_pMaterialSystemHardwareConfig )
		return false;

	if ( g_pMaterialSystemHardwareConfig->GetDXSupportLevel() < 90 || !g_pMaterialSystemHardwareConfig->SupportsHDR() )
		return false;

	if ( !s_DeferredAlbedo )
		s_DeferredAlbedo.InitRenderTarget( 0, 0, RT_SIZE_FULL_FRAME_BUFFER, IMAGE_FORMAT_RGBA16161616F, MATERIAL_RT_DEPTH_SHARED, false, "_rt_DeferredAlbedo" );
	if ( !s_DeferredNormal )
		s_DeferredNormal.InitRenderTarget( 0, 0, RT_SIZE_FULL_FRAME_BUFFER, IMAGE_FORMAT_RGBA16161616F, MATERIAL_RT_DEPTH_SHARED, false, "_rt_DeferredNormal" );
	if ( !s_DeferredPosition )
		s_DeferredPosition.InitRenderTarget( 0, 0, RT_SIZE_FULL_FRAME_BUFFER, IMAGE_FORMAT_RGBA16161616F, MATERIAL_RT_DEPTH_SHARED, false, "_rt_DeferredPosition" );
	if ( !s_DeferredIndirect )
		s_DeferredIndirect.InitRenderTarget( 0, 0, RT_SIZE_FULL_FRAME_BUFFER, IMAGE_FORMAT_RGBA16161616F, MATERIAL_RT_DEPTH_SHARED, false, "_rt_DeferredIndirect" );

	if ( !s_DeferredCombine.IsValid() )
	{
		KeyValues *pVMTKeyValues = new KeyValues( "screenspace_general" );
		pVMTKeyValues->SetString( "$pixshader", "deferred_combine_ps20" );
		pVMTKeyValues->SetString( "$basetexture", "_rt_DeferredAlbedo" );
		pVMTKeyValues->SetString( "$texture1", "_rt_DeferredNormal" );
		pVMTKeyValues->SetString( "$texture2", "_rt_DeferredPosition" );
		pVMTKeyValues->SetString( "$texture3", "_rt_DeferredIndirect" );
		pVMTKeyValues->SetInt( "$linearread_basetexture", 1 );
		pVMTKeyValues->SetInt( "$linearread_texture1", 1 );
		pVMTKeyValues->SetInt( "$linearread_texture2", 1 );
		pVMTKeyValues->SetInt( "$linearread_texture3", 1 );
		s_DeferredCombine.Init( "__deferred_combine", TEXTURE_GROUP_CLIENT_EFFECTS, pVMTKeyValues );
	}

	return s_DeferredAlbedo && s_DeferredNormal && s_DeferredPosition && s_DeferredIndirect && s_DeferredCombine.IsValid();
}

static void SetFloatMaterialVar( IMaterial *pMaterial, const char *pName, float value )
{
	bool bFound = false;
	IMaterialVar *pVar = pMaterial->FindVar( pName, &bFound, false );
	if ( bFound )
		pVar->SetFloatValue( value );
}

static void SetVectorMaterialVars( IMaterial *pMaterial, const char *pPrefix, const Vector &value, float w )
{
	char varName[16];
	Q_snprintf( varName, sizeof( varName ), "%s_X", pPrefix );
	SetFloatMaterialVar( pMaterial, varName, value.x );
	Q_snprintf( varName, sizeof( varName ), "%s_Y", pPrefix );
	SetFloatMaterialVar( pMaterial, varName, value.y );
	Q_snprintf( varName, sizeof( varName ), "%s_Z", pPrefix );
	SetFloatMaterialVar( pMaterial, varName, value.z );
	Q_snprintf( varName, sizeof( varName ), "%s_W", pPrefix );
	SetFloatMaterialVar( pMaterial, varName, w );
}

bool DeferredRendering_BeginGBuffer( const CViewSetup &view, int viewID )
{
	if ( !r_deferred.GetBool() || viewID != VIEW_MAIN || !EnsureDeferredTargets() )
		return false;

	CMatRenderContextPtr pRenderContext( materials );
	pRenderContext->SetRenderTargetEx( 0, s_DeferredAlbedo );
	pRenderContext->SetRenderTargetEx( 1, s_DeferredNormal );
	pRenderContext->SetRenderTargetEx( 2, s_DeferredPosition );
	pRenderContext->SetRenderTargetEx( 3, s_DeferredIndirect );
	pRenderContext->Viewport( view.x, view.y, view.width, view.height );
	pRenderContext->ClearColor4ub( 0, 0, 0, 0 );
	pRenderContext->ClearBuffers( true, true, false );
	pRenderContext->SetIntRenderingParameter( INT_RENDERPARM_ENABLE_FIXED_LIGHTING, ENABLE_FIXED_LIGHTING_OUTPUTMRTS_FOR_DEFERRED_LIGHTING );

	return true;
}

void DeferredRendering_EndGBufferAndComposite( const CViewSetup &view )
{
	CMatRenderContextPtr pRenderContext( materials );
	pRenderContext->SetIntRenderingParameter( INT_RENDERPARM_ENABLE_FIXED_LIGHTING, ENABLE_FIXED_LIGHTING_NONE );
	pRenderContext->SetRenderTargetEx( 3, NULL );
	pRenderContext->SetRenderTargetEx( 2, NULL );
	pRenderContext->SetRenderTargetEx( 1, NULL );
	pRenderContext->SetRenderTarget( NULL );
	pRenderContext->Viewport( view.x, view.y, view.width, view.height );

	if ( !s_DeferredCombine.IsValid() )
		return;

	Vector lightDir, lightColor, ambient;
	ParseVectorConVar( r_deferred_lightdir, Vector( -0.35f, -0.45f, -0.82f ), lightDir );
	ParseVectorConVar( r_deferred_lightcolor, Vector( 1.0f, 0.95f, 0.85f ), lightColor );
	ParseVectorConVar( r_deferred_ambient, Vector( 0.035f, 0.04f, 0.05f ), ambient );

	if ( lightDir.NormalizeInPlace() < 1e-3f )
		lightDir.Init( -0.35f, -0.45f, -0.82f );

	IMaterial *pMaterial = s_DeferredCombine;
	SetVectorMaterialVars( pMaterial, "$C0", lightDir, r_deferred_debug.GetFloat() );
	SetVectorMaterialVars( pMaterial, "$C1", ambient, 0.0f );
	SetVectorMaterialVars( pMaterial, "$C2", lightColor, 0.0f );

	pRenderContext->DrawScreenSpaceRectangle( pMaterial, view.x, view.y, view.width, view.height,
		view.x, view.y, view.x + view.width - 1, view.y + view.height - 1,
		s_DeferredAlbedo->GetActualWidth(), s_DeferredAlbedo->GetActualHeight() );
}

void DeferredRendering_Shutdown()
{
	s_DeferredCombine.Shutdown();
	s_DeferredIndirect.Shutdown();
	s_DeferredPosition.Shutdown();
	s_DeferredNormal.Shutdown();
	s_DeferredAlbedo.Shutdown();
}

class CDeferredRenderGameSystem : public CAutoGameSystem
{
public:
	virtual void Shutdown()
	{
		DeferredRendering_Shutdown();
	}
};

static CDeferredRenderGameSystem s_DeferredRenderGameSystem;
