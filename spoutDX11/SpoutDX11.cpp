//
//			SpoutDX11.cpp
//
//		Functions to manage DirectX9 texture sharing
//
// ====================================================================================
//		Revisions :
//
//		09.10.20	- separated from SpoutDirectX class
//		23.01.21	- Create DX9 examples
//		23.01.21	- Change d3dpp.EnableAutoDepthStencil to TRUE so examples work
//		28.01.21	- Conversion for 2.007 support class
//		01.03.21	- Vertices sener and receiver completed
//		07.03.21	- Change HoldFps to allow numerator and denominator
//		11.06.21	- Add documentation
//		27.10.21	- ReceiveSenderData - use LongToHandle before cast
//		26.09.23	- CheckSender - CreateSharedTexture to new width and height for size change
//					- SendSurface - add update flag to allow a fixed sender size if false
//		06.12.23	- OpenDirectX uses string find instead of shlwapi PathStripPath
//					- SelectSenderPanel use _access instead of PathFileExists
//					- OpenDirectX - revise old plugin workaround.
//		11.07.24	- SelectSenderPanel - allow for UNICODE build : _wcsicmp / _tcsicmp
//		14.07.24	- Add sendernames functions from SpoutDX.cpp
//					- Update SelectSender for list box and dialog centre position
//		15.07.24	- SelectSender - after cast of window handle to long 
//					  convert to a string of 8 characters without new line
//		29.08.24	- ReadTexture - remove !frame.IsFrameCountEnabled() condition
//		11.10.25	- CreateSharedTexture - change switch (LOWORD(res)) to switch (res)
//
// ====================================================================================
/*

	Copyright (c) 2020-2025. Lynn Jarvis. All rights reserved.

	Redistribution and use in source and binary forms, with or without modification, 
	are permitted provided that the following conditions are met:

		1. Redistributions of source code must retain the above copyright notice, 
		   this list of conditions and the following disclaimer.

		2. Redistributions in binary form must reproduce the above copyright notice, 
		   this list of conditions and the following disclaimer in the documentation 
		   and/or other materials provided with the distribution.

	THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"	AND ANY 
	EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES 
	OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE	ARE DISCLAIMED. 
	IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, 
	INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, 
	PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS 
	INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
	LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
	OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/

#include "SpoutDX11.h"

//
// Class: spoutDX11
//
// Functions to manage DirectX9 texture sharing.
//
// Refer to source code for further details.
//

spoutDX11::spoutDX11() {

		m_pDevice = nullptr;
	m_bDeviceIsExternal = false;
	m_bSpoutInitialized = false;
	m_dxShareHandle = NULL;
	m_pSharedTexture = nullptr;
	m_dwFormat = D3DFMT_A8R8G8B8;
	m_SenderNameSetup[0]=0;
	m_SenderName[0]=0;
	m_Width = 0;
	m_Height = 0;

}

spoutDX11::~spoutDX11() {

	ReleaseSender();
	CloseDirectX();

}


//
// Group: DirectX9
//

// Function: OpenDirectX
// Initialize and prepare DirectX 9.
// Retain a class object and device.
bool spoutDX11::OpenDirectX(HWND hWnd)
{
	// The application supplies its Direct3D 11 device (SetDevice).
	(void)hWnd;
	return m_pDevice != nullptr;
}

// Function: CloseDirectX
// Close DirectX9 and free resources.
void spoutDX11::CloseDirectX()
{
	SpoutLogNotice("spoutDX11::CloseDirectX");
	m_pDevice = nullptr;
}

// Function: CreateDX9object
// Create a DX9 object.


// Function: CreateDX9device
// Create a DX9 device.


// Function: GetDX9object
// Return the class DirectX9 object.


// Function: GetDevice
// Return the class DirectX9 device.
DX11Device* spoutDX11::GetDevice()
{
	return m_pDevice;
}

// Function: SetDevice
// Set the DirectX9 device to be used subsequently.
// The class DX9 object and device are not created or used
// if the device is set externally.
void spoutDX11::SetDevice(DX11Device* pDevice)
{
	SpoutLogNotice("spoutDX11::SetDevice (0x%.7X)", PtrToUint(pDevice));
	m_pDevice = pDevice;
	m_bDeviceIsExternal = (pDevice != nullptr);
}

//
// Group: Sender
//


//---------------------------------------------------------
// Function: SetSenderName
// Set name for sender creation.
//   If no name is specified, the executable name is used. 
bool spoutDX11::SetSenderName(const char* sendername)
{
	if (!sendername) {
		// Executable name default
		// (GetExeName - see SpoutUtils)
		strcpy_s(m_SenderName, 256, GetExeName().c_str());
	}
	else {
		strcpy_s(m_SenderName, 256, sendername);
	}

	// If a sender with this name is already registered, create an incremented name
	int i = 1;
	char name[256]{};
	strcpy_s(name, 256, m_SenderName);
	if (sendernames.FindSenderName(name)) {
		do {
			sprintf_s(name, 256, "%s_%d", m_SenderName, i);
			i++;
		} while (sendernames.FindSenderName(name));
	}
	// Re-set the global sender name
	strcpy_s(m_SenderName, 256, name);

	return true;
}

//---------------------------------------------------------
// Function: SendSurface
// Send DirectX9 surface using the surface format.
//
//   bUpdate - update the sender size
//     - If true (default), size changes are handled by SendSurface.
//     - If false, the sender is created but not updated.
//       This allows a fixed sender size because DirectX 9 uses "StretchRect"
//       to copy the surface to the sender shared texture.
//
bool spoutDX11::SendSurface(DX11Surface* pSurface, bool bUpdate)
{
	// Quit if no data
	if (!pSurface)
		return false;

	// Get the surface details
	D3DSURFACE_DESC desc;
	ZeroMemory(&desc, sizeof(desc));
	pSurface->GetDesc(&desc);
	if (desc.Width == 0 || desc.Height == 0)
		return false;

	desc.Format = D3DFMT_A8R8G8B8; //forces the BeatDrop's Spout Sender to ARGB format that easily fix the Spout Sender renderer (e.g. MD1 effects with only invert or only solarize enabled).

	// Create or update the sender
	if (bUpdate || !m_bSpoutInitialized) {
		if (!CheckSender(desc.Width, desc.Height, (DWORD)desc.Format)) {
			printf("CheckSender failed\n");
			return false;
		}
	}

	// Check the sender mutex for access the shared texture
	if (frame.CheckTextureAccess()) {
		// Copy the surface to the sender's shared texture
		// Both must have the same size and format
		WriteSurface(m_pDevice, pSurface, m_pSharedTexture);
		// Signal a new frame while the mutex is locked
		frame.SetNewFrame();
		// Allow access to the shared texture
		frame.AllowTextureAccess();
	}

	return true;
}


//---------------------------------------------------------
// Function: ReleaseSender
// Close receiver and release resources.
// A new sender is created or updated by all sending functions.
void spoutDX11::ReleaseSender()
{
	if (m_pSharedTexture)
		m_pSharedTexture->Release();

	if (m_bSpoutInitialized)
		sendernames.ReleaseSenderName(m_SenderName);

	m_pSharedTexture = nullptr;
	m_dxShareHandle = nullptr;

	m_Width = 0;
	m_Height = 0;
	m_SenderName[0] = 0;
	m_bSpoutInitialized = false;

}


//---------------------------------------------------------
// Function: IsInitialized
// Initialization status.
bool spoutDX11::IsInitialized()
{
	return m_bSpoutInitialized;
}

//---------------------------------------------------------
// Function: GetName
// Sender name.
const char * spoutDX11::GetName()
{
	return m_SenderName;
}

//---------------------------------------------------------
// Function: GetWidth
// Sender width.
unsigned int spoutDX11::GetWidth()
{
	return m_Width;
}

//---------------------------------------------------------
// Function: GetHeight
// Sender height.
unsigned int spoutDX11::GetHeight()
{
	return m_Height;
}

//---------------------------------------------------------
// Function: GetFps
// Sender frame rate.
double spoutDX11::GetFps()
{
	return (frame.GetSenderFps());
}

//---------------------------------------------------------
// Function: GetFrame
// Sender frame number.
long spoutDX11::GetFrame()
{
	return (frame.GetSenderFrame());
}



//
// Receiver
//


//
// Group: Receiver
//

//---------------------------------------------------------
// Function: SetReceiverName
// Specify sender for connection
//
//   The application will not connect to any other unless the user selects one
//   If that sender closes, the application will wait for the nominated sender to open 
//   If no name is specified, the receiver will connect to the active sender
void spoutDX11::SetReceiverName(const char * SenderName)
{
	if (SenderName && SenderName[0]) {
		strcpy_s(m_SenderNameSetup, 256, SenderName);
		strcpy_s(m_SenderName, 256, SenderName);
	}
}

//---------------------------------------------------------
// Function: ReceiveTexture
//  Copy from the sender shared texture
//
//	- Connect to a sender
//	- Set class variables for sender name, width and height
//  - If the sender has changed size, set a flag for the application to 
//	  re-allocate the receiving texture if IsUpdated() returns true.
//	  The receiving texture must be the same format.
//  - Copy the sender shared texture to the user texture or image.
//
bool spoutDX11::ReceiveTexture(DX11Texture* &pTexture)
{
	// Try to receive texture details from a sender
	if (ReceiveSenderData()) {

		// Was the shared texture handle retrieved ?
		if (!m_dxShareHandle)
			return false;

		// The sender name, width, height, format, shared texture handle and pointer have been retrieved.
		// update the receiving texture
		ReadTexture(m_pDevice, pTexture);

		// Found a sender
		m_bConnected = true;

	} // sender exists
	else {
		// There is no sender or the connected sender closed.
		ReleaseReceiver(false);
		// Let the application know.
		m_bConnected = false;
	}

	// ReceiveTexture fails if there is no sender or the connected sender closed.
	return m_bConnected;

}


//---------------------------------------------------------
// Function: ReleaseReceiver
// Close receiver and release resources ready to connect to another sender.
void spoutDX11::ReleaseReceiver(bool waitForReconnect)
{
	if (!m_bSpoutInitialized)
		return;

	SpoutLogNotice("ReleaseReceiver(%s)", m_SenderName);

	// Restore the sender name if one was specified by SetReceiverName
	if (m_SenderNameSetup[0])
		strcpy_s(m_SenderName, 256, m_SenderNameSetup);
	else
		m_SenderName[0] = 0;

	// Wait 4 frames in manual cleanup paths, but avoid blocking the render path
	// when a sender disappears mid-frame.
	if (waitForReconnect)
		Sleep(67);

	if (m_pSharedTexture)
		m_pSharedTexture->Release();
	m_pSharedTexture = nullptr;
	m_dxShareHandle = nullptr;

	// Close the named access mutex and frame counting semaphore.
	frame.CloseAccessMutex();
	frame.CleanupFrameCount();

	// Zero width and height so that they are reset when a sender is found
	m_Width = 0;
	m_Height = 0;

	// Initialize again when a sender is found
	m_bSpoutInitialized = false;
	m_bUpdated = false;

}

//---------------------------------------------------------
// Function: SelectSender
// Open sender selection dialog.
bool spoutDX11::SelectSender(HWND hwnd)
{
	//
	// Use SpoutPanel if available
	//
	// SpoutPanel opens either centred on the cursor position 
	// or on the application window if the handle is passed in.

	// For a valid window handle, convert hwnd to chars
	// for the SpoutPanel command line
	char* msg = nullptr;
	if (hwnd) {
		// Window handle is an 32 bit unsigned value
		// Cast to long of 8 characters without new line
		msg = new char[256];
		sprintf_s(msg, 256, "%8.8ld\n", HandleToLong(hwnd));
	}

	if (!SelectSenderPanel(msg)) {

		// If SpoutPanel is not available use a SpoutMessageBox for sender selection.
		// Note that SpoutMessageBox is modal and will interrupt the host program.

		// create a local sender list
		std::vector<std::string> senderlist = GetSenderList();

		// Get the active sender index "selected".
		// The index is passed in to SpoutMessageBox and used as the current combobox item.
		int selected = 0;
		char sendername[256]{};
		if (GetActiveSender(sendername))
			selected = GetSenderIndex(sendername);

		// SpoutMessageBox opens either centred on the cursor position 
		// or on the application window if the handle is passed in.
		if (!hwnd) {
			POINT pt={};
			GetCursorPos(&pt);
			SpoutMessageBoxPosition(pt);
		}

		// Show the SpoutMessageBox even if the list is empty.
		// This makes it clear to the user that no senders are running.
		if (SpoutMessageBox(hwnd, NULL, "Select sender", MB_OKCANCEL, senderlist, selected) == IDOK && !senderlist.empty()) {
			// Release the receiver and set the selected sender as active for the next receive
			ReleaseReceiver();
			SetActiveSender(senderlist[selected].c_str());
			// Set the opened flag in the same way as for SelectSenderPanel
			// to indicate that the user has selected a sender.
			// This is tested in CheckSpoutPanel.
			m_bSpoutPanelOpened = true;
		}
	}

	if (msg) delete[] msg;

	return true;
}

//---------------------------------------------------------
// Function: IsUpdated
// Query whether the sender has changed.
//
//   Must be checked at every cycle before receiving data. 
//   If this is not done, the receiving functions fail.
bool spoutDX11::IsUpdated()
{
	bool bRet = m_bUpdated;
	m_bUpdated = false; // Reset the update flag
	return bRet;
}


//---------------------------------------------------------
// Function: IsConnected
// Query sender connection.
//
//   If the sender closes, receiving functions return false,  
//   but connection can be tested at any time.
bool spoutDX11::IsConnected()
{
	return m_bConnected;
}

//---------------------------------------------------------
// Function: IsFrameNew
// Query received frame status
//
//   The receiving texture or pixel buffer is refreshed if the sender has produced a new frame  
//   This can be queried to process texture data only for new frames.
bool spoutDX11::IsFrameNew()
{
	return m_bNewFrame;
}


//---------------------------------------------------------
// Function: GetSenderHandle
// Received sender share handle.
HANDLE spoutDX11::GetSenderHandle()
{
	return m_dxShareHandle;
}

//---------------------------------------------------------
// Function: GetSenderFormat
// Get sender DirectX texture format.
DWORD spoutDX11::GetSenderFormat()
{
	return m_dwFormat;
}


//---------------------------------------------------------
// Function: GetSenderName
// Get sender name.
const char * spoutDX11::GetSenderName()
{
	return m_SenderName;
}

//---------------------------------------------------------
// Function: GetSenderWidth
// Get sender width.
unsigned int spoutDX11::GetSenderWidth()
{
	return m_Width;
}

//---------------------------------------------------------
// Function: GetSenderHeight
// Get sender height.
unsigned int spoutDX11::GetSenderHeight()
{
	return m_Height;

}

//---------------------------------------------------------
// Function: GetSenderFps
// Get sender frame rate.
double spoutDX11::GetSenderFps()
{
	return frame.GetSenderFps();
}

//---------------------------------------------------------
// Function: GetSenderFrame
// Get sender frame number.
long spoutDX11::GetSenderFrame()
{
	return frame.GetSenderFrame();
}

//
// Group: Sender names
//

//---------------------------------------------------------
// Function: GetSenderCount
// Number of senders
int spoutDX11::GetSenderCount()
{
	return sendernames.GetSenderCount();
}

//---------------------------------------------------------
// Function: GetSender
// Sender item name in the sender names set
bool spoutDX11::GetSender(int index, char* sendername, int sendernameMaxSize)
{
	return sendernames.GetSender(index, sendername, sendernameMaxSize);
}

//---------------------------------------------------------
// Function: GetSenderList
// Return a list of current senders
std::vector<std::string> spoutDX11::GetSenderList()
{
	std::vector<std::string> list;
	int nSenders = GetSenderCount();
	if (nSenders > 0) {
		char sendername[256]{};
		for (int i=0; i<nSenders; i++) {
			if (GetSender(i, sendername))
				list.push_back(sendername);
		}
	}
	return list;
}

//---------------------------------------------------------
// Function: GetSenderIndex
// Sender index into the set of names
int spoutDX11::GetSenderIndex(const char* sendername)
{
	return sendernames.GetSenderIndex(sendername);
}

//---------------------------------------------------------
// Function: GetSenderInfo
// Sender information
bool spoutDX11::GetSenderInfo(const char* sendername, unsigned int& width, unsigned int& height, HANDLE& dxShareHandle, DWORD& dwFormat)
{
	return sendernames.GetSenderInfo(sendername, width, height, dxShareHandle, dwFormat);
}

//---------------------------------------------------------
// Function: GetActiveSender
// Current active sender name
bool spoutDX11::GetActiveSender(char* Sendername)
{
	return sendernames.GetActiveSender(Sendername);
}

//---------------------------------------------------------
// Function: SetActiveSender
// Set sender as active
bool spoutDX11::SetActiveSender(const char* Sendername)
{
	return sendernames.SetActiveSender(Sendername);
}

//---------------------------------------------------------
// Function: GetMaxSenders
// Get user Maximum senders allowed
int spoutDX11::GetMaxSenders()
{
	return(sendernames.GetMaxSenders());
}

//---------------------------------------------------------
// Function: SetMaxSenders
// Set user Maximum senders allowed
void spoutDX11::SetMaxSenders(int maxSenders)
{
	sendernames.SetMaxSenders(maxSenders);
}


//---------------------------------------------------------
// Function: HoldFps
// Frame rate control with desired frames per second.
void spoutDX11::HoldFps(int fps)
{
	frame.HoldFps(fps);
}


//
// Group: Utility
//

//---------------------------------------------------------
// Function: CreateSharedTexture
// Create a shared DirectX9 texture
// by giving it a sharehandle variable - dxShareHandle.
// - for a SENDER   : the sharehandle is NULL and a new texture is created
// - for a RECEIVER : the sharehandle is valid and a handle to the existing shared texture is created
bool spoutDX11::CreateSharedTexture(DX11Device* pDevice, unsigned int width, unsigned int height, D3DFORMAT format, DX11Texture* &dxTexture, HANDLE &dxShareHandle)
{
	if (!pDevice) {
		SpoutLogError("spoutDX11::CreateSharedTexture - NULL device");
		return false;
	}
	// printf("spoutDX11::CreateSharedTexture(0x%7X, %d, %d, %d, 0x%.7X, 0x%.7X)\n", PtrToUint(pDevice), width, height, format, PtrToUint(dxTexture), LOWORD(dxShareHandle) );

	if (dxTexture) dxTexture->Release();
	dxTexture = nullptr; // nothing is left to release if the creation below fails

	DX11Texture* pTexture = nullptr;
	HANDLE dxHandle = dxShareHandle;

	HRESULT res = pDevice->CreateTexture(width,
		height,
		1,
		D3DUSAGE_RENDERTARGET,
		format, // default is D3DFMT_A8R8G8B8 - may be set externally
		D3DPOOL_DEFAULT, // Required by interop spec
		&pTexture, // local texture
		&dxHandle);	// local share handle 

	// USAGE may also be D3DUSAGE_DYNAMIC and pay attention to format and resolution!!!
	// USAGE, format and size for sender and receiver must all match
	if (FAILED(res)) {
		char tmp[256];
		sprintf_s(tmp, 256, "spoutDX11::CreateSharedTexture(0x%.7X, %d, %d, %d, 0x%.7X, 0x%.7X)\n", PtrToUint(pDevice), width, height, format, PtrToUint(pTexture), LOWORD(dxHandle));
		strcat_s(tmp, 256, "Error");
		// sprintf_s(tmp, 256, "spoutDX11::CreateSharedTexture error %d (0x%.X) - ", LOWORD(res), LOWORD(res) );
		switch (res) {
		case ERROR_INVALID_PARAMETER:
			strcat_s(tmp, 256, "    ERROR_INVALID_PARAMETER");
			break;
		case D3DERR_INVALIDCALL:
			strcat_s(tmp, 256, "    D3DERR_INVALIDCALL");
			break;
		case D3DERR_OUTOFVIDEOMEMORY:
			strcat_s(tmp, 256, "    D3DERR_OUTOFVIDEOMEMORY");
			break;
		case E_OUTOFMEMORY:
			strcat_s(tmp, 256, "    E_OUTOFMEMORY");
			break;
		default:
			strcat_s(tmp, 256, "    Unknown error");
			break;
		}
		SpoutLogFatal("%s", tmp);

		return false;
	}

	dxTexture = pTexture;
	dxShareHandle = dxHandle;

	SpoutLogNotice("spoutDX11::CreateSharedTexture %dx%d - format %d - handle 0x%.7X", width, height, (int)format, LOWORD(dxShareHandle));

	return true;

} // end CreateSharedTexture



//
// Private functions
//


//---------------------------------------------------------
// If a sender has not been created yet
//    o Make sure DirectX is initialized
//    o Create a shared texture for the sender
//    o Create a sender using the DX11 shared texture handle
// If the sender exists, test for size or format change
//    o Re-create the class shared texture to the new size
//    o Update the sender and class variables
bool spoutDX11::CheckSender(unsigned int width, unsigned int height, DWORD dwFormat)
{
	if (width == 0 || height == 0)
		return false;

	// The sender needs a name
	// Default is the executable name
	if (!m_SenderName[0]) {
		SetSenderName();
	}

	if (!m_bSpoutInitialized) {

		// Make sure DirectX is initialized
		if (!OpenDirectX())
			return false;

		// Save width and height to test for sender size changes
		m_Width = width;
		m_Height = height;
		m_dwFormat = dwFormat;

		// Create a shared texture for the sender
		// A sender creates a new texture with a new share handle
		m_dxShareHandle = nullptr;
		if (!CreateSharedTexture(m_pDevice, m_Width, m_Height, (D3DFORMAT)m_dwFormat, m_pSharedTexture, m_dxShareHandle))
			return false; // no texture to share, so no sender
		// Create a sender using the DX11 shared texture handle (m_dxShareHandle)
		// and specifying the same texture format
		m_bSpoutInitialized = sendernames.CreateSender(m_SenderName, m_Width, m_Height, m_dxShareHandle, (DX11UsingDirect3D9() ? m_dwFormat : (DWORD)DXGI_FORMAT_B8G8R8A8_UNORM));

		// This could be a separate function SetHostPath
		SharedTextureInfo info;
		if (!sendernames.getSharedInfo(m_SenderName, &info)) {
			SpoutLogWarning("spoutDX11::SetHostPath(%s) - could not get sender info", m_SenderName);
			// printf("spoutGL::SetHostPath(%s) - could not get sender info\n", m_SenderName);
			return false;
		}
		char exepath[256]{};
		GetModuleFileNameA(NULL, exepath, sizeof(exepath));
		// Description is defined as wide chars, but the path is stored as byte chars
		strcpy_s((char*)info.description, 256, exepath);
		if (!sendernames.setSharedInfo(m_SenderName, &info)) {
			SpoutLogWarning("spoutDX11::SetHostPath(%s) - could not set sender info", m_SenderName);
		}

		// Create a sender mutex for access to the shared texture
		frame.CreateAccessMutex(m_SenderName);

		// Enable frame counting so the receiver gets frame number and fps
		frame.EnableFrameCount(m_SenderName);
	}
	// Initialized but has the source texture changed size ?
	else if (m_Width != width || m_Height != height || m_dwFormat != dwFormat) {

		// Re-create the class shared texture with the new size
		if (m_pSharedTexture) m_pSharedTexture->Release();
		m_pSharedTexture = nullptr;
		m_dxShareHandle = nullptr;
		CreateSharedTexture(m_pDevice, width, height, (D3DFORMAT)m_dwFormat, m_pSharedTexture, m_dxShareHandle);
		// Update the sender and class variables
		sendernames.UpdateSender(m_SenderName, width, height, m_dxShareHandle, (DX11UsingDirect3D9() ? m_dwFormat : (DWORD)DXGI_FORMAT_B8G8R8A8_UNORM));
		m_Width = width;
		m_Height = height;
		m_dwFormat = dwFormat;

	} // endif initialization or size checks

	return true;

}

//---------------------------------------------------------
// Write to a DirectX9 system memory surface



//---------------------------------------------------------
// COPY FROM A GPU DX9 SURFACE TO THE SHARED DX9 TEXTURE
// The source surface must have been created using the same device as the texture
bool spoutDX11::WriteSurface(DX11Device* pDevice, DX11Surface* surface, DX11Texture* dxTexture)
{
	DX11Surface* texture_surface = nullptr;
	HRESULT hr = dxTexture->GetSurfaceLevel(0, &texture_surface); // destination texture surface
	if (SUCCEEDED(hr)) {
		// StretchRect is a GPU copy
		hr = pDevice->StretchRect(surface, NULL, texture_surface, NULL, D3DTEXF_NONE);
		if(SUCCEEDED(hr)) {
			// It is necessary to flush the command queue
			// or the data is not ready for the receiver to read.
			// Adapted from : https://msdn.microsoft.com/en-us/library/windows/desktop/bb172234%28v=vs.85%29.aspx
			// Also see : http://www.ogre3d.org/forums/viewtopic.php?f=5&t=50486
			DX11Query* pEventQuery = nullptr;
			pDevice->CreateQuery(D3DQUERYTYPE_EVENT, &pEventQuery) ;
			if(pEventQuery) {
				pEventQuery->Issue(D3DISSUE_END) ;
				for (int i = 0; i < 1000 && S_FALSE == pEventQuery->GetData(NULL, 0, D3DGETDATA_FLUSH); i++)
					Sleep(0);
				pEventQuery->Release(); // Must be released or causes a leak and reference count increment
			}
			texture_surface->Release(); // GetSurfaceLevel added a reference
			return true;
		}
		texture_surface->Release();
	}

	return false;
}


//---------------------------------------------------------
//	o Connect to a sender and inform the application to update texture dimensions
//	o Check for user sender selection
//  o Receive texture details from the sender for write to the user texture
//  o Retrieve width, height, format, share handle and texture pointer
bool spoutDX11::ReceiveSenderData()
{
	m_bUpdated = false;

	// Make sure DirectX is initialized
	if (!OpenDirectX())
		return false;

	// Initialization is recorded in this class for sender or receiver
	// m_Width or m_Height are established when the receiver connects to a sender
	char sendername[256];
	strcpy_s(sendername, 256, m_SenderName);

	// Check the entered Sender name to see if it exists
	if (sendername[0] == 0) {
		// Passed name was null, so find the active sender
		if (!sendernames.GetActiveSender(sendername))
			return false; // No sender
	}

	// If SpoutPanel has been opened, the active sender name could be different
	if (CheckSpoutPanel(sendername, 256)) {
		// Disable the setup name
		m_SenderNameSetup[0] = 0;
	}

	// Now we have either an existing sender name or the active sender name

	// Save current sender name and dimensions to test for change
	unsigned int width = m_Width;
	unsigned int height = m_Height;
	DWORD dwFormat = m_dwFormat;
	HANDLE dxShareHandle = m_dxShareHandle;

	// Try to get the sender information
	// Retreive width, height, sharehandle and format.
	SharedTextureInfo info;
	if (sendernames.getSharedInfo(sendername, &info)) {

		// Memoryshare not supported (no texture share handle)
		if (info.shareHandle == 0) {
			ReleaseReceiver(false);
			return false;
		}

		width = info.width;
		height = info.height;
		// For 64 bit
		dxShareHandle = (HANDLE)(LongToHandle((long)info.shareHandle));
		dwFormat = info.format;
		// printf("Found sender (%dx%d) format = %d, handle = 0x%.7X\n", width, height, dwFormat, PtrToUint(dxShareHandle) );

		// Only two sender texture formats can be used.
		//     21 =	D3DFMT_A8R8G8B8
		//     22 = D3DFMT_X8R8G8B8
		// For a D3D11 sender, use the default D3DFMT_A8R8G8B8.
		if (!(dwFormat == D3DFMT_A8R8G8B8 || dwFormat == D3DFMT_X8R8G8B8))
			dwFormat = D3DFMT_A8R8G8B8;

		// Access the sender shared texture

		// The shared texture handle will be different
		//   o for a new sender
		//   o for texture size or format change
		if (dxShareHandle != m_dxShareHandle) {
			// Release everything and start again
			ReleaseReceiver(false);
			// Update the sender share handle
			m_dxShareHandle = dxShareHandle;
			m_Width = width;
			m_Height = height;
			m_dwFormat = dwFormat;
			// Initialize again with the newly connected sender values
			CreateReceiver(sendername, width, height, dwFormat);
			m_bUpdated = true; // Return to update the receiving texture or image
		}

		// Connected and intialized
		// Sender name, width, height, format, texture pointer and share handle have been retrieved

		// The application can now create a copy of the sender texture using m_dxShareHandle
		return true;

	} // end find sender

	// There is no sender or the connected sender closed
	m_dxShareHandle = nullptr;
	m_Width = 0;
	m_Height = 0;
	m_dwFormat = 0;

	return false;

}


//
// COPY FROM A SENDER'S SHARED TEXTURE TO A DX9 TEXTURE
//
bool spoutDX11::ReadTexture(DX11Device* pDevice, DX11Texture* &dxTexture)
{
	if (!pDevice || m_Width == 0 || m_Height == 0 || !m_dxShareHandle)
		return false;

	bool bRet = false;

	// Access the sender shared texture
	if (frame.CheckTextureAccess()) {
		m_bNewFrame = frame.GetNewFrame();

		// Re-link the shared handle only when the sender changes size or handle.
		// Recreating the DX9 texture every frame is expensive and can destabilize
		// self-feedback sender/receiver setups.
		if (!dxTexture || m_bUpdated) {
			if (dxTexture) {
				dxTexture->Release();
				dxTexture = nullptr;
			}

			bRet = CreateSharedTexture(pDevice,
				m_Width, m_Height,
				(D3DFORMAT)m_dwFormat,
				dxTexture,
				m_dxShareHandle);
			m_bUpdated = false; // Reset the update flag after we've handled it

			// printf("bRet = %d\n", bRet);

		}
		else bRet = (dxTexture != nullptr);

		// Allow access to the shared texture only after this thread owns it.
		frame.AllowTextureAccess();
	}
	else {
		bRet = (dxTexture != nullptr);
	}

	return bRet;
}

// Create receiver resources for a new sender
void spoutDX11::CreateReceiver(const char * SenderName, unsigned int width, unsigned int height, DWORD dwFormat)
{
	SpoutLogNotice("CreateReceiver(%s, %d x %d)", SenderName, width, height);

	if (m_bSpoutInitialized)
		ReleaseReceiver(false);

	// Create a named sender mutex for access to the sender's shared texture
	frame.CreateAccessMutex(SenderName);

	// Enable frame counting to get the sender frame number and fps
	frame.EnableFrameCount(SenderName);

	// Set class globals
	strcpy_s(m_SenderName, 256, SenderName);
	m_Width = width;
	m_Height = height;
	m_dwFormat = dwFormat;

	m_bSpoutInitialized = true;

}


//
// The following functions are adapted from equivalents in SpoutSDK.cpp
// for applications not using the entire Spout SDK.
//

//
// Open dialog for the user to select a sender
// Optional message argument
//
bool spoutDX11::SelectSenderPanel(const char* message)
{
	HANDLE hMutex1 = NULL;
	HMODULE module = NULL;
	char path[MAX_PATH]={};
	char drive[MAX_PATH]={};
	char dir[MAX_PATH]={};
	char fname[MAX_PATH]={};
	char UserMessage[512]={};

	if (message && *message) {
		strcpy_s(UserMessage, 512, message); // could be an arg or a user message
	}

	// The selected sender is then the "Active" sender and this receiver switches to it.
	// If Spout is not installed, SpoutPanel.exe has to be in the same folder
	// as this executable. This rather complicated process avoids having to use a dialog
	// which causes problems with host GUI messaging.

	// First find if there has been a Spout installation >= 2.002 with an install path for SpoutPanel.exe
	path[0] = 0;
	if (!ReadPathFromRegistry(HKEY_CURRENT_USER, "Software\\Leading Edge\\SpoutPanel", "InstallPath", path)) {
		// Path not registered so find the path of the host program
		// where SpoutPanel should have been copied
		module = GetModuleHandle(NULL);
		GetModuleFileNameA(module, path, MAX_PATH);
		_splitpath_s(path, drive, MAX_PATH, dir, MAX_PATH, fname, MAX_PATH, NULL, 0);
		_makepath_s(path, MAX_PATH, drive, dir, "SpoutPanel", ".exe");
	}

	if (path[0]) {
		// Does SpoutPanel.exe exist in this path ?
		if(_access(path, 0) == -1) {
			// Try the current working directory
			if (_getcwd(path, MAX_PATH)) {
				strcat_s(path, MAX_PATH, "\\SpoutPanel.exe");
				// Does SpoutPanel exist here?
				if (_access(path, 0) == -1) {
					return false;
				}
			}
		}
	}
	

	// Check whether the panel is already running
	// Try to open the application mutex.
	hMutex1 = OpenMutexA(MUTEX_ALL_ACCESS, 0, "SpoutPanel");
	if (!hMutex1) {
		// No mutex, so not running, so can open it
		// Use ShellExecuteEx so we can test its return value later
		ZeroMemory(&m_ShExecInfo, sizeof(m_ShExecInfo));
		m_ShExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
		m_ShExecInfo.fMask = SEE_MASK_NOCLOSEPROCESS;
		m_ShExecInfo.hwnd = NULL;
		m_ShExecInfo.lpVerb = NULL;
		m_ShExecInfo.lpFile = (LPCSTR)path;
		m_ShExecInfo.lpParameters = UserMessage;
		m_ShExecInfo.lpDirectory = NULL;
		m_ShExecInfo.nShow = SW_SHOW;
		m_ShExecInfo.hInstApp = NULL;
		ShellExecuteExA(&m_ShExecInfo);

		//
		// The flag "m_bSpoutPanelOpened" is set here to indicate that the user
		// has opened the panel to select a sender. This flag is local to 
		// this process so will not affect any other receiver instance
		// Then when the selection panel closes, sender name is tested
		//
		m_bSpoutPanelOpened = true;

	}
	else {
		// The mutex exists, so another instance is already running.
		// Find the SpoutPanel window and bring it to the top.
		// SpoutPanel is opened as topmost anyway but pop it to
		// the front in case anything else has stolen topmost.
		HWND hWnd = FindWindowA(NULL, (LPCSTR)"SpoutPanel");
		if (hWnd && IsWindow(hWnd)) {
			SetForegroundWindow(hWnd);
			// prevent other windows from hiding the dialog
			// and open the window wherever the user clicked
			SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_ASYNCWINDOWPOS | SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE);
		}
		else if (path[0]) {
			// If the window was not found but the mutex exists
			// and SpoutPanel is installed, it has crashed.
			// Terminate the process and the mutex or the mutex will remain
			// and SpoutPanel will not be started again.
			PROCESSENTRY32 pEntry{};
			pEntry.dwSize = sizeof(pEntry);
			bool done = false;
			// Take a snapshot of all processes and threads in the system
			HANDLE hProcessSnap = CreateToolhelp32Snapshot(TH32CS_SNAPALL, 0);
			if (hProcessSnap == INVALID_HANDLE_VALUE) {
				SpoutLogError("spoutDX::OpenSpoutPanel - CreateToolhelp32Snapshot error");
			}
			else {
				// Retrieve information about the first process
				BOOL hRes = Process32First(hProcessSnap, &pEntry);
				if (!hRes) {
					SpoutLogError("spoutDX::OpenSpoutPanel - Process32First error");
					CloseHandle(hProcessSnap);
				}
				else {
					// Look through all processes to find SpoutPanel
					while (hRes && !done) {
#ifdef UNICODE
						_wcsicmp(pEntry.szExeFile, L"SpoutPanel.exe");
#else
						_tcsicmp(pEntry.szExeFile, _T("SpoutPanel.exe"));
#endif
						HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, 0, pEntry.th32ProcessID);
						if (hProcess != NULL) {
							// Terminate SpoutPanel and it's mutex if it opened
							TerminateProcess(hProcess, 9);
							CloseHandle(hProcess);
							done = true;
						}

						if (!done)
							hRes = Process32Next(hProcessSnap, &pEntry); // Get the next process
						else
							hRes = 0; // found SpoutPanel
					}
					CloseHandle(hProcessSnap);
				}
			}
			// Now SpoutPanel will start the next time the user activates it
		} // endif SpoutPanel crashed
	} // endif SpoutPanel already open

	// If we opened the mutex, close it now or it is never released
	if (hMutex1) CloseHandle(hMutex1);

	return true;

} // end SelectSenderPanel

//
// Check whether SpoutPanel opened and return the new sender name
//
bool spoutDX11::CheckSpoutPanel(char *sendername, int maxchars)
{
	// If SpoutPanel has been activated, test if the user has clicked OK
	if (m_bSpoutPanelOpened) { // User has activated spout panel

		SharedTextureInfo TextureInfo;
		HANDLE hMutex = NULL;
		DWORD dwExitCode;
		char newname[256];
		bool bRet = false;

		// Must find the mutex to signify that SpoutPanel has opened
		// and then wait for the mutex to close
		hMutex = OpenMutexA(MUTEX_ALL_ACCESS, 0, "SpoutPanel");

		// Has it been activated 
		if (!m_bSpoutPanelActive) {
			// If the mutex has been found, set the active flag true and quit
			// otherwise on the next round it will test for the mutex closed
			if (hMutex) m_bSpoutPanelActive = true;
		}
		else if (!hMutex) { // It has now closed
			m_bSpoutPanelOpened = false; // Don't do this part again
			m_bSpoutPanelActive = false;
			// call GetExitCodeProcess() with the hProcess member of
			// global SHELLEXECUTEINFO to get the exit code from SpoutPanel
			if (m_ShExecInfo.hProcess) {
				GetExitCodeProcess(m_ShExecInfo.hProcess, &dwExitCode);
				// Only act if exit code = 0 (OK)
				if (dwExitCode == 0) {
					// SpoutPanel has been activated and OK clicked
					// Test the active sender which should have been set by SpoutPanel
					newname[0] = 0;
					if (!sendernames.GetActiveSender(newname)) {
						// Otherwise the sender might not be registered.
						// SpoutPanel always writes the selected sender name to the registry.
						if (ReadPathFromRegistry(HKEY_CURRENT_USER, "Software\\Leading Edge\\SpoutPanel", "Sendername", newname)) {
							// Register the sender if it exists
							if (newname[0] != 0) {
								if (sendernames.getSharedInfo(newname, &TextureInfo)) {
									// If not already registered
									if (!sendernames.FindSenderName(newname)) {
										// Register in the list of senders and make it the active sender
										sendernames.RegisterSenderName(newname);
										sendernames.SetActiveSender(newname);
									}
								}
							}
						}
					}
					// Now do we have a valid sender name ?
					if (newname[0] != 0) {
						// Pass back the new name
						strcpy_s(sendername, maxchars, newname);
						bRet = true;
					} // endif valid sender name
				} // endif SpoutPanel OK
			} // got the exit code
		} // endif no mutex so SpoutPanel has closed
		// If we opened the mutex, close it now or it is never released
		if (hMutex) CloseHandle(hMutex);
		return bRet;
	} // SpoutPanel has not been opened

	return false;

}
