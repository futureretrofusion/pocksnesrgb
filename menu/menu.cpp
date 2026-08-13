#include <errno.h>

#include "sal.h"
#include "menu.h"
#include "snapshot.h"
#include "snes9x.h"
#include "gfx.h"
#include "memmap.h"
#include "soundux.h"

/* FRF_PSRGB_V0130_RUNTIME_LOG_SWITCH
 * Production default: no PocketSNESRGB state/video diagnostic spam.
 * Re-enable at build time with -DPSRGB_RUNTIME_LOGGING=1.
 */
#ifndef PSRGB_RUNTIME_LOGGING
#define PSRGB_RUNTIME_LOGGING 0
#endif
#if PSRGB_RUNTIME_LOGGING
#define PSRGB_LOG(...) fprintf(stderr,__VA_ARGS__)
#else
#define PSRGB_LOG(...) do { } while(0)
#endif


#define MAX_DISPLAY_CHARS			40

#define ROM_SELECTOR_SAVE_DEFAULT_DIR		0
#define ROM_SELECTOR_MAIN_MENU			1
#define ROM_SELECTOR_DEFAULT_FOCUS		2
#define ROM_SELECTOR_ROM_START			3

static u16 mMenuBackground[SAL_SCREEN_WIDTH * SAL_SCREEN_HEIGHT];

static s32 mMenutileXscroll=0;
static s32 mMenutileYscroll=0;
static s32 mTileCounter=0;
static s32 mQuickSavePresent=0;
static u32 mPreviewingState=0;

static s8 mMenuText[30][MAX_DISPLAY_CHARS];

static struct SAL_DIRECTORY_ENTRY *mRomList=NULL;
static s32 mRomCount;
static s8 mRomDir[SAL_MAX_PATH]={""};

static struct SAVE_STATE mSaveState[10];  // holds the filenames for the savestate and "inuse" flags
static s8 mSaveStateName[SAL_MAX_PATH]={""};       // holds the last filename to be scanned for save states
static s8 mRomName[SAL_MAX_PATH]={""};
static s8 mSystemDir[SAL_MAX_PATH];
static struct MENU_OPTIONS *mMenuOptions=NULL;
static u16 mTempFb[SNES_WIDTH*SNES_HEIGHT_EXTENDED];

									
void DefaultMenuOptions(void)
{
	mMenuOptions->frameSkip=0;   //auto
	mMenuOptions->soundEnabled = 1; 
	mMenuOptions->volume=25; 
	mMenuOptions->cpuSpeed=336; 
	mMenuOptions->country=0;
	mMenuOptions->showFps=0;
	mMenuOptions->soundRate=44100;
	mMenuOptions->stereo=1;
	mMenuOptions->fullScreen=0;
	mMenuOptions->autoSaveSram=1;
	mMenuOptions->soundSync=1;
}

s32 LoadMenuOptions(const char *path, const char *filename, const char *ext,
			const char *optionsmem, s32 maxSize, s32 showMessage)
{
	s8 fullFilename[SAL_MAX_PATH];
	s8 _filename[SAL_MAX_PATH];
	s8 _ext[SAL_MAX_PATH];
	s8 _path[SAL_MAX_PATH];
	s32 size=0;

	sal_DirectorySplitFilename(filename, _path, _filename, _ext);
	strcpy(fullFilename,path);
    sal_DirectoryCombine(fullFilename,_filename);
    strcat(fullFilename,".");
    strcat(fullFilename,ext);
	return sal_FileLoad(fullFilename,(u8*)optionsmem,maxSize,(u32*)&size);
}

s32 SaveMenuOptions(const char *path, const char *filename, const char *ext,
			const char *optionsmem, s32 maxSize, s32 showMessage)
{
	s8 fullFilename[SAL_MAX_PATH];
	s8 _filename[SAL_MAX_PATH];
	s8 _ext[SAL_MAX_PATH];
	s8 _path[SAL_MAX_PATH];
	
	if (showMessage)
	{
		PrintTitle("");
		sal_VideoPrint(8,120,"Saving...",SAL_RGB(31,31,31));
		sal_VideoFlip(1);
	}

	sal_DirectorySplitFilename(filename, _path, _filename, _ext);
	strcpy(fullFilename,path);
    sal_DirectoryCombine(fullFilename,_filename);
    strcat(fullFilename,".");
    strcat(fullFilename,ext);
	return sal_FileSave(fullFilename,(u8*)optionsmem,maxSize);
}

s32 DeleteMenuOptions(const char *path, const char *filename,
			const char *ext, s32 showMessage)
{
	s8 fullFilename[SAL_MAX_PATH];
	s8 _filename[SAL_MAX_PATH];
	s8 _ext[SAL_MAX_PATH];
	s8 _path[SAL_MAX_PATH];
	
	if (showMessage)
	{
		PrintTitle("");
		sal_VideoPrint(8,120,"Deleting...",SAL_RGB(31,31,31));
		sal_VideoFlip(1);
	}

	sal_DirectorySplitFilename(filename, _path, _filename, _ext);
	strcpy(fullFilename,path);
    sal_DirectoryCombine(fullFilename,_filename);
    strcat(fullFilename,".");
    strcat(fullFilename,ext);
	sal_FileDelete(fullFilename);
	return SAL_OK;
}

s32 LoadLastSelectedRomPos() // Try to get the last selected rom position from a config file
{
	char lastselfile[SAL_MAX_PATH];
	s32 savedval = ROM_SELECTOR_DEFAULT_FOCUS;
	strcpy(lastselfile, sal_DirectoryGetHome());
	sal_DirectoryCombine(lastselfile, "lastselected.opt");
	FILE * pFile;
	pFile = fopen (lastselfile,"r+");
	if (pFile != NULL) {
		fscanf (pFile, "%i", &savedval);
		fclose (pFile);
	}
	return savedval;
}

void SaveLastSelectedRomPos(s32 pospointer) // Save the last selected rom position in a config file
{
	char lastselfile[SAL_MAX_PATH];
	strcpy(lastselfile, sal_DirectoryGetHome());
	sal_DirectoryCombine(lastselfile, "lastselected.opt");
	FILE * pFile;
	pFile = fopen (lastselfile,"w+");
	fprintf (pFile, "%i", pospointer);
	fclose (pFile);
}

void DelLastSelectedRomPos() // Remove the last selected rom position config file
{
	char lastselfile[SAL_MAX_PATH];
	strcpy(lastselfile, sal_DirectoryGetHome());
	sal_DirectoryCombine(lastselfile, "lastselected.opt");
	remove (lastselfile);
}

void MenuPause()
{
	sal_InputWaitForPress();
	sal_InputWaitForRelease();
}

s32 MenuMessageBox(const char *message1, const char *message2,
			const char *message3, enum MENU_MESSAGE_BOX_MODE mode)
{
  s32 select=0;
  s32 subaction=-1;
  u32 keys=0;
  
  sal_InputIgnore();
  while(subaction==-1)
  {
     keys=sal_InputPollRepeat();
     if (keys & SAL_INPUT_UP) 
     {
       select=SAL_OK; // Up
     }
     if (keys & SAL_INPUT_DOWN) 
     {
       select=SAL_ERROR; // Down
     }
     if ((keys&INP_BUTTON_MENU_SELECT) || (keys&INP_BUTTON_MENU_CANCEL))
     {
        subaction=select;
     }
     PrintTitle("Message Box");
     sal_VideoPrint(8,50,message1,SAL_RGB(31,31,31));
     sal_VideoPrint(8,60,message2,SAL_RGB(31,31,31));
     sal_VideoPrint(8,70,message3,SAL_RGB(31,31,31));
     switch(mode)
     {
        case MENU_MESSAGE_BOX_MODE_YESNO: // yes no input
	       if(select==SAL_OK)
	       {
			  PrintBar(120-4);
	          sal_VideoPrint(8,120,"YES",SAL_RGB(31,31,31));
	          sal_VideoPrint(8,140,"NO",SAL_RGB(31,31,31));
	       }
	       else
	       {
			  PrintBar(140-4);
	          sal_VideoPrint(8,120,"YES",SAL_RGB(31,31,31));
	          sal_VideoPrint(8,140,"NO",SAL_RGB(31,31,31));
	       }
	       break;
	case MENU_MESSAGE_BOX_MODE_PAUSE: 
			PrintBar(120-4);
			sal_VideoPrint(8,120,"Press button to continue",SAL_RGB(31,31,31));
			break;
	case MENU_MESSAGE_BOX_MODE_MSG:
			subaction=SAL_OK;
			break;
     }
     sal_VideoFlip(1);
  }
  sal_InputIgnore();
  return(subaction);
}

void PrintTitle(const char *title)
{	
	sal_ImageDraw(mMenuBackground,SAL_SCREEN_WIDTH, SAL_SCREEN_HEIGHT,0,0);	
}

void PrintBar(u32 givenY)
{
	//sal_ImageDraw(mHighLightBar,HIGHLIGHT_BAR_WIDTH, HIGHLIGHT_BAR_HEIGHT,0,givenY);
	sal_HighlightBar( 262, HIGHLIGHT_BAR_HEIGHT, 0, givenY);
}

void freeRomLists()
{
	//free rom list buffers
	if(mRomList != NULL) free(mRomList);
	mRomList = NULL;
}

void DefaultRomListItems()
{
	s32 i;

	strcpy(mRomList[ROM_SELECTOR_SAVE_DEFAULT_DIR].displayName,"Save default directory");
	strcpy(mRomList[ROM_SELECTOR_MAIN_MENU].displayName,"Main menu");
	mRomList[ROM_SELECTOR_DEFAULT_FOCUS].displayName[0]=0;
}

static
void SwapDirectoryEntry(struct SAL_DIRECTORY_ENTRY *salFrom, struct SAL_DIRECTORY_ENTRY *salTo)
{
	struct SAL_DIRECTORY_ENTRY temp;

	//Copy salFrom to temp entry
	strcpy(temp.displayName, salFrom->displayName);
	strcpy(temp.filename, salFrom->filename);
	temp.type = salFrom->type;

	//Copy salTo to salFrom
	strcpy(salFrom->displayName, salTo->displayName);
	strcpy(salFrom->filename,salTo->filename);
	salFrom->type=salTo->type;

	//Copy temp entry to salTo
	strcpy(salTo->displayName, temp.displayName);
	strcpy(salTo->filename, temp.filename);
	salTo->type=temp.type;
		
}

int FileScan()
{
	s32 itemCount=0, fileCount=0, dirCount=0;
	s32 x,a,b,startIndex=ROM_SELECTOR_DEFAULT_FOCUS+1;
	s8 text[50];
	s8 filename[SAL_MAX_PATH];
	s8 path[SAL_MAX_PATH];
	s8 ext[SAL_MAX_PATH];
	struct SAL_DIR d;

	freeRomLists();

#if 0
	PrintTitle("File Scan");
	sal_VideoPrint(8,120,"Scanning Directory...",SAL_RGB(31,31,31));
	sal_VideoFlip(1);
#endif
	if(sal_DirectoryGetItemCount(mRomDir,&itemCount)==SAL_ERROR)
	{
		return SAL_ERROR;
	}

	mRomCount=ROM_SELECTOR_ROM_START+itemCount;

	mRomList=(SAL_DIRECTORY_ENTRY*)malloc(sizeof(struct SAL_DIRECTORY_ENTRY)*mRomCount);

	//was there enough memory?
	if(mRomList == NULL)
	{
		MenuMessageBox("Could not allocate memory","Too many files","",MENU_MESSAGE_BOX_MODE_PAUSE);
		//not enough memory - try the minimum
		mRomList=(SAL_DIRECTORY_ENTRY*)malloc(sizeof(struct SAL_DIRECTORY_ENTRY)*ROM_SELECTOR_ROM_START);
		mRomCount=ROM_SELECTOR_ROM_START;
		if (mRomList == NULL)
		{
			//still no joy
			MenuMessageBox("Dude, I'm really broken now","Restart system","never do this again",MENU_MESSAGE_BOX_MODE_PAUSE);
			mRomCount = -1;
			return SAL_ERROR;
		}
	}

	//Add default items
	DefaultRomListItems();

	if (itemCount>0)
	{
		if (sal_DirectoryOpen(mRomDir, &d)==SAL_OK)
		{
			//Dir opened, now stream out details
			x=0;
			while(sal_DirectoryRead(&d, &mRomList[x+startIndex])==SAL_OK)
			{
				//Dir entry read
#if 0	
				PrintTitle("File Scan");
				sprintf(text,"Fetched item %d of %d",x, itemCount-1);
				sal_VideoPrint(8,120,text,SAL_RGB(31,31,31));
				PrintBar(228-4);
				sal_VideoPrint(0,228,mRomDir,SAL_RGB(0,0,0));
				sal_VideoFlip(1);
#endif	
				if (mRomList[x+startIndex].type == SAL_FILE_TYPE_FILE)
				{
					sal_DirectorySplitFilename(mRomList[x+startIndex].filename,path,filename,ext);
					if(
						sal_StringCompare(ext,"zip") == 0 ||
						sal_StringCompare(ext,"smc") == 0 ||
						sal_StringCompare(ext,"sfc") == 0 ||
						sal_StringCompare(ext,"fig") == 0 /* Super WildCard dump */ ||
						sal_StringCompare(ext,"swc") == 0 /* Super WildCard dump */)
					{
						fileCount++;
						x++;
					}
				}
				else
				{
					dirCount++;
					x++;
				}
				
			}
			mRomCount=ROM_SELECTOR_ROM_START+dirCount+fileCount;
			sal_DirectoryClose(&d);
		}
		else
		{
			return SAL_ERROR;
		}

#if 0
		PrintTitle("File Scan");
		sal_VideoPrint(8,120,"Sorting items...",SAL_RGB(31,31,31));
		sal_VideoFlip(1);
#endif
		int lowIndex=0;
		//Put all directory entries at the top
		for(a=startIndex;a<startIndex+dirCount;a++)
		{
			if (mRomList[a].type == SAL_FILE_TYPE_FILE)
			{
				for(b=a+1;b<mRomCount;b++)
				{
					if (mRomList[b].type == SAL_FILE_TYPE_DIRECTORY)
					{
						SwapDirectoryEntry(&mRomList[a],&mRomList[b]);
						break;
					}
				}
			}
		}

		//Now sort directory entries
		for(a=startIndex;a<startIndex+dirCount;a++)
		{
			lowIndex=a;		
			for(b=a+1;b<startIndex+dirCount;b++)
			{
				if (sal_StringCompare(mRomList[b].displayName, mRomList[lowIndex].displayName) < 0)
				{
					//this index is lower
					lowIndex=b;
				}
			}
			//lowIndex should index next lowest value
			SwapDirectoryEntry(&mRomList[lowIndex],&mRomList[a]);
		}

		//Now sort file entries
		for(a=startIndex+dirCount;a<mRomCount;a++)
		{
			lowIndex=a;		
			for(b=a+1;b<mRomCount;b++)
			{
				if (sal_StringCompare(mRomList[b].displayName, mRomList[lowIndex].displayName) < 0)
				{
					//this index is lower
					lowIndex=b;
				}
			}
			//lowIndex should index next lowest value
			SwapDirectoryEntry(&mRomList[lowIndex],&mRomList[a]);
		}

	}

	return SAL_OK;
}

s32 UpdateRomCache()
{
	s8 filename[SAL_MAX_PATH];
	PrintTitle("CRC Lookup");
	sal_VideoPrint(8,120,"Saving cache to disk...",SAL_RGB(31,31,31));
	sal_VideoFlip(1);

	strcpy(filename,mRomDir);
	sal_DirectoryCombine(filename,"romcache.dat");
	sal_FileSave(filename, (u8*)&mRomList[0], sizeof(struct SAL_DIRECTORY_ENTRY)*(mRomCount));

	return SAL_OK;
}

s32 FileSelect()
{
	s8 text[SAL_MAX_PATH];
	s8 previewPath[SAL_MAX_PATH];
	s8 previousRom[SAL_MAX_PATH];
	u16 romPreview[262 * 186];
	bool8 havePreview = FALSE;
	s32 action=0;
	s32 smooth=0;
	u16 color=0;
	s32 i=0;
	s32 focus=ROM_SELECTOR_DEFAULT_FOCUS;
	s32 menuExit=0;
	s32 scanstart=0,scanend=0;
	u32 keys=0;
	s32 size=0, check=SAL_OK;
	
	previousRom[0] = '\0';
	
	if (FileScan() != SAL_OK)
	{
		strcpy(mRomDir, sal_DirectoryGetUser());
		if (FileScan() != SAL_OK)
		{
			MenuMessageBox("Home directory inaccessible","","",MENU_MESSAGE_BOX_MODE_PAUSE);
			mRomCount=ROM_SELECTOR_DEFAULT_FOCUS;
			menuExit = 1;
			return 0;
		}
	}
	
	focus = LoadLastSelectedRomPos(); //try to load a saved position in the romlist

	smooth=focus<<8;
	sal_InputIgnore();
	while (menuExit==0)
	{
		keys=sal_InputPollRepeat();
		
		if (keys & INP_BUTTON_MENU_SELECT)
		{
			switch(focus)
			{
				case ROM_SELECTOR_SAVE_DEFAULT_DIR: //Save default directory
					DelLastSelectedRomPos(); //delete any previously saved position in the romlist
					SaveMenuOptions(mSystemDir, DEFAULT_ROM_DIR_FILENAME, DEFAULT_ROM_DIR_EXT, mRomDir, strlen(mRomDir), 1);
					break;

				case ROM_SELECTOR_MAIN_MENU: //Return to menu
					action=0;
					menuExit=1;
					break;
				
				case ROM_SELECTOR_DEFAULT_FOCUS: //blank space - do nothing
					break;
					
				default:
					// normal file or dir selected
					if (mRomList[focus].type == SAL_FILE_TYPE_DIRECTORY)
					{
						//Check for special directory names "." and ".."
						if (sal_StringCompare(mRomList[focus].filename,".") == 0)
						{
							//goto root directory

						}
						else if (sal_StringCompare(mRomList[focus].filename,"..") == 0)
						{
							// up a directory
							//Remove a directory from RomPath and rescan
							//Code below will never let you go further up than \SD Card\ on the Gizmondo
							//This is by design.
							sal_DirectoryGetParent(mRomDir);
							FileScan();
							focus=ROM_SELECTOR_DEFAULT_FOCUS; // default menu to non menu item
														// just to stop directory scan being started 
							smooth=focus<<8;
							sal_InputIgnore();
							break;
						}
						else
						{
							//go to sub directory
							sal_DirectoryCombine(mRomDir,mRomList[focus].filename);
							FileScan();
							focus=ROM_SELECTOR_DEFAULT_FOCUS; // default menu to non menu item
														// just to stop directory scan being started 
							smooth=focus<<8;
						}
					}
					else
					{
						// user has selected a rom, so load it
						SaveLastSelectedRomPos(focus); // save the current position in the romlist
						strcpy(mRomName, mRomDir);
						sal_DirectoryCombine(mRomName,mRomList[focus].filename);
						mQuickSavePresent=0;  // reset any quick saves
						action=1;
						menuExit=1;
					}
					sal_InputIgnore();
					break;
			}
		}
		else if (keys & INP_BUTTON_MENU_CANCEL) {
			sal_InputWaitForRelease();

			action=0;
			menuExit=1;
		}
		else if ((keys & (SAL_INPUT_UP | SAL_INPUT_DOWN))
		      && (keys & (SAL_INPUT_UP | SAL_INPUT_DOWN)) != (SAL_INPUT_UP | SAL_INPUT_DOWN))
		{
			if (keys & SAL_INPUT_UP)
				focus--; // Up
			else if (keys & SAL_INPUT_DOWN)
				focus++; // Down
		}
		else if ((keys & (SAL_INPUT_LEFT | SAL_INPUT_RIGHT))
		      && (keys & (SAL_INPUT_LEFT | SAL_INPUT_RIGHT)) != (SAL_INPUT_LEFT | SAL_INPUT_RIGHT))
		{
			if (keys & SAL_INPUT_LEFT)
				focus-=12;
			else if (keys & SAL_INPUT_RIGHT)
				focus+=12;
			
			if (focus>mRomCount-1)
				focus=mRomCount-1;
			else if (focus<0)
				focus=0;

			smooth=(focus<<8)-1;
		}

		if (focus>mRomCount-1)
		{
			focus=0;
			smooth=(focus<<8)-1;
		}
		else if (focus<0)
		{
			focus=mRomCount-1;
			smooth=(focus<<8)-1;
		}

		// Draw screen:
		PrintTitle("ROM selection");

		if (strcmp(mRomList[focus].displayName, previousRom) != 0) {
			char dummy[SAL_MAX_PATH], fileNameNoExt[SAL_MAX_PATH];
			sal_DirectorySplitFilename(mRomList[focus].filename, dummy, fileNameNoExt, dummy);
			sprintf(previewPath, "%s/previews/%s.%s", sal_DirectoryGetHome(), fileNameNoExt, "png");
			strcpy(previousRom, mRomList[focus].displayName);
			havePreview = sal_ImageLoad(previewPath, &romPreview, 262, 186) != SAL_ERROR;
			if (havePreview) {
				sal_VideoBitmapDim(romPreview, 262 * 186);
			}
		}

		if (havePreview) {
			sal_ImageDraw(romPreview, 262, 186, 0, 16);
		}

		smooth=smooth*7+(focus<<8); smooth>>=3;

		scanstart=focus-15;
		if (scanstart<0) scanstart=0;
		scanend = focus+15;
		if (scanend>mRomCount) scanend=mRomCount;
		
		for (i=scanstart;i<scanend;i++)
		{
			s32 x=0,y=0;
      
			y=(i<<4)-(smooth>>4);
			x=0;
			y+=112 - 28;
			if (y<=48 - 28 || y>=232 - 36) continue;
           
			if (i==focus)
			{
				color=SAL_RGB(31,31,31);
				PrintBar(y-4);
			}
			else
			{
				color=SAL_RGB(31,31,31);
			}

			 
			// Draw Directory icon if current entry is a directory
			if(mRomList[i].type == SAL_FILE_TYPE_DIRECTORY)
			{
				sprintf(text,"<%s>",mRomList[i].displayName);
				sal_VideoPrint(x,y,text,color);
			}
			else
			{
				sal_VideoPrint(x,y,mRomList[i].displayName,color);
			}

			
		}

		sal_VideoPrint(0,4,mRomDir,SAL_RGB(31,8,8));

		sal_VideoFlip(1);
		usleep(10000);
	}
	sal_InputIgnore();

	freeRomLists();

	return action;
}

/* FRF_PSRGB_V0127B_SAVESTATE_FORWARD_DECLS
 * V27A helper definitions are later in this PocketSNES menu.cpp layout.
 * Declare them before the first save-state call site for C++98.
 */
static void PSRGBMakeStatePath(s8 *out,const char *leaf);
static void PSRGBRestoreCoreRenderTarget(void);

/* FRF_PSRGB_V0129C_MENU_PROGDIR_BRIDGE */
bool8 PSRGBStateFileExists(const char *filename);
bool8 PSRGBStateFileDelete(const char *filename);

/* FRF_PSRGB_V0131_SAFE_SLOT_FILENAMES
 *
 * Do not depend on sal_DirectorySplitFilename() for an Amiga volume/assign
 * path.  Extract the leaf from '/', '\\' or ':' ourselves, strip the ROM
 * extension, and sanitize it to a plain portable leaf filename.
 */
static void ScanSaveStates(s8 *romname)
{
    s32 i;
    size_t j;
    size_t n;
    const char *base;
    const char *q;
    const char *dot=NULL;
    s8 stem[SAL_MAX_PATH];

    if(!romname || !*romname)
        return;

    base=(const char *)romname;
    for(q=(const char *)romname; *q; ++q)
        if(*q=='/' || *q=='\\' || *q==':')
            base=q+1;

    for(q=base; *q; ++q)
        if(*q=='.')
            dot=q;

    n=dot && dot>base ? (size_t)(dot-base) : strlen(base);
    if(n>SAL_MAX_PATH-16)
        n=SAL_MAX_PATH-16;

    for(j=0;j<n;++j)
    {
        unsigned char c=(unsigned char)base[j];
        if((c>='A'&&c<='Z') || (c>='a'&&c<='z') ||
           (c>='0'&&c<='9') || c=='-' || c=='_')
            stem[j]=(s8)c;
        else
            stem[j]='_';
    }
    stem[n]=0;

    if(stem[0]==0)
        strcpy((char *)stem,"game");

    for(i=0;i<10;++i)
    {
        snprintf((char *)mSaveState[i].filename,SAL_MAX_PATH,
                 "%s.%s%d",stem,SAVESTATE_EXT,(int)i);
        mSaveState[i].filename[SAL_MAX_PATH-1]=0;

        PSRGBMakeStatePath(mSaveState[i].fullFilename,
                           (const char *)mSaveState[i].filename);

        mSaveState[i].inUse=
            PSRGBStateFileExists((const char *)mSaveState[i].fullFilename) ? 1 : 0;
    }

    strncpy((char *)mSaveStateName,(const char *)romname,SAL_MAX_PATH-1);
    mSaveStateName[SAL_MAX_PATH-1]=0;
}

static
bool8 LoadStateTemp()
{
    s8 name[SAL_MAX_PATH];
    bool8 ret;

    PSRGBMakeStatePath(name,".psrgb_preview.svt");
    ret=S9xUnfreezeGame((const char *)name);

    if(!ret)
        PSRGB_LOG("[PSRGB STATE] preview restore failed: %s\n",name);

    return ret;
}

static
bool8 SaveStateTemp()
{
    s8 name[SAL_MAX_PATH];
    bool8 ret;

    PSRGBMakeStatePath(name,".psrgb_preview.svt");
    ret=S9xFreezeGame((const char *)name);

    if(!ret)
        PSRGB_LOG("[PSRGB STATE] preview backup failed: %s\n",name);

    return ret;
}

static
void DeleteStateTemp()
{
    s8 name[SAL_MAX_PATH];

    PSRGBMakeStatePath(name,".psrgb_preview.svt");
    (void)PSRGBStateFileDelete((const char *)name);
}

static
bool8 LoadStateFile(s8 *filename)
{
    bool8 ret;

    if(!filename || !*filename)
        return FALSE;

    ret=S9xUnfreezeGame((const char *)filename);

    if(!ret)
        PSRGB_LOG("[PSRGB STATE] LOAD FAILED: %s\n",filename);
    else
        PSRGB_LOG("[PSRGB STATE] loaded: %s\n",filename);

    return ret;
}

/* FRF_PSRGB_V0129D_SAVESTATEFILE_DECL_FIX */
static
bool8 SaveStateFile(s8 *filename)
{
    if(!filename || !*filename) return FALSE;

    PSRGB_LOG("[PSRGB STATE] save request: %s\n",filename);

    if(!S9xFreezeGame((const char *)filename))
    {
        PSRGB_LOG("[PSRGB STATE] SAVE FAILED: %s\n",filename);
        return FALSE;
    }

    if(!PSRGBStateFileExists((const char *)filename))
    {
        PSRGB_LOG("[PSRGB STATE] SAVE reopen failed: %s\n",filename);
        return FALSE;
    }

    PSRGB_LOG("[PSRGB STATE] SAVE OK: %s\n",filename);
    return TRUE;
}

u32 IsPreviewingState()
{
	return mPreviewingState;
}

/* FRF_PSRGB_V0129_TEN_SLOT_SAVESTATE_MENU
 *
 * The original handheld UI rendered only the current slot number and relied
 * on hidden directional paging.  Render all ten slots simultaneously.
 *
 * Snapshot paths remain:
 *   PROGDIR:<rom>.sv0 ... PROGDIR:<rom>.sv9
 */
/* FRF_PSRGB_V0131_DIRECT_TEN_SLOT_TRANSACTION
 *
 * V29 removed the old preview browser but retained its temporary
 * SaveStateTemp/LoadStateTemp transaction.  That makes every real save depend
 * on an unnecessary second freeze/unfreeze.  This selector writes the current
 * paused core state directly to the highlighted slot and verifies it by
 * rescanning the exact file.
 */
static s32 SaveStateSelect(s32 mode)
{
    static s32 saveno=0;
    s8 text[128];
    s8 status[128];
    const char *title;
    u32 keys=0;
    s32 done=0;
    s32 result=0;
    s32 i;

    if(mRomName[0]==0)
        return 0;

    if(saveno<0 || saveno>9)
        saveno=0;

    status[0]=0;
    ScanSaveStates(mRomName);
    sal_InputIgnore();

    while(!done)
    {
        keys=sal_InputPollRepeat();

        if(keys & (SAL_INPUT_UP | SAL_INPUT_LEFT))
        {
            --saveno;
            if(saveno<0) saveno=9;
            status[0]=0;
        }
        else if(keys & (SAL_INPUT_DOWN | SAL_INPUT_RIGHT))
        {
            ++saveno;
            if(saveno>9) saveno=0;
            status[0]=0;
        }

        if(keys & INP_BUTTON_MENU_CANCEL)
        {
            result=0;
            done=1;
        }
        else if(keys & INP_BUTTON_MENU_SELECT)
        {
            if(mode==SAVESTATE_MODE_SAVE)
            {
                if(SaveStateFile(mSaveState[saveno].fullFilename))
                {
                    /* Do not trust only the return value: prove the slot file
                     * can be reopened through the same runtime path. */
                    ScanSaveStates(mRomName);

                    if(mSaveState[saveno].inUse)
                        sprintf((char *)status,"SLOT %d SAVED",saveno);
                    else
                        sprintf((char *)status,"SLOT %d: FILE NOT FOUND",saveno);
                }
                else
                {
                    sprintf((char *)status,"SLOT %d: SNAPSHOT WRITE FAILED",saveno);
                }
            }
            else if(mode==SAVESTATE_MODE_LOAD)
            {
                ScanSaveStates(mRomName);

                if(!mSaveState[saveno].inUse)
                {
                    sprintf((char *)status,"SLOT %d IS EMPTY",saveno);
                }
                else if(LoadStateFile(mSaveState[saveno].fullFilename))
                {
                    result=100;
                    done=1;
                }
                else
                {
                    sprintf((char *)status,"SLOT %d: SNAPSHOT LOAD FAILED",saveno);
                }
            }
            else if(mode==SAVESTATE_MODE_DELETE)
            {
                ScanSaveStates(mRomName);

                if(!mSaveState[saveno].inUse)
                {
                    sprintf((char *)status,"SLOT %d IS EMPTY",saveno);
                }
                else
                {
                    sprintf((char *)text,"Delete SLOT %d?",saveno);
                    if(MenuMessageBox(text,"This cannot be undone","",
                                      MENU_MESSAGE_BOX_MODE_YESNO)==SAL_OK)
                    {
                        (void)PSRGBStateFileDelete(
                            (const char *)mSaveState[saveno].fullFilename);
                        ScanSaveStates(mRomName);

                        if(mSaveState[saveno].inUse)
                            sprintf((char *)status,"SLOT %d: DELETE FAILED",saveno);
                        else
                            sprintf((char *)status,"SLOT %d DELETED",saveno);
                    }
                }
            }
        }

        if(mode==SAVESTATE_MODE_SAVE)
            title="Save State";
        else if(mode==SAVESTATE_MODE_LOAD)
            title="Load State";
        else
            title="Delete State";

        PrintTitle(title);

        sal_VideoPrint(8,20,
            "UP/DOWN choose - SELECT use - CANCEL back",
            SAL_RGB(31,31,31));

        for(i=0;i<10;i++)
        {
            s32 y=44+(i*16);

            if(i==saveno)
                PrintBar((u32)(y-4));

            sprintf((char *)text,"SLOT %d    %s",
                    i,mSaveState[i].inUse ? "SAVED" : "EMPTY");

            sal_VideoPrint(16,y,text,SAL_RGB(31,31,31));
        }

        if(status[0])
            sal_VideoPrint(8,208,status,SAL_RGB(31,31,31));

        if(mode==SAVESTATE_MODE_SAVE)
            sal_VideoPrint(8,224,"Saved slots stay visible for verification",
                           SAL_RGB(31,31,31));
        else if(mode==SAVESTATE_MODE_LOAD)
            sal_VideoPrint(8,224,"Only SAVED slots can be loaded",
                           SAL_RGB(31,31,31));
        else
            sal_VideoPrint(8,224,"Select deletes highlighted slot",
                           SAL_RGB(31,31,31));

        sal_VideoFlip(1);
        usleep(10000);
    }

    PSRGBRestoreCoreRenderTarget();
    sal_InputIgnore();

    return result;
}

static
void RenderMenu(const char *menuName, s32 menuCount, s32 menuSmooth, s32 menufocus)
{
	
	s32 i=0;
	u16 color=0;
	PrintTitle(menuName);

    	for (i=0;i<menuCount;i++)
    	{
      		int x=0,y=0;

      		y=(i<<4)-(menuSmooth>>4);
		x=8;
      		y+=112 - 28;

      		if (y<=48 - 28 || y>=232 - 36) continue;
      
      		if (i==menufocus)
      		{
        		color=SAL_RGB(31,31,31);
			PrintBar(y-4);
      		}
      		else
      		{
        		color=SAL_RGB(31,31,31);
      		}

      		sal_VideoPrint(x,y,mMenuText[i],color);
    	}
}

static
s32 SaveStateMenu(void)
{
	s32 menuExit=0,menuCount=SAVESTATE_MENU_COUNT,menufocus=0,menuSmooth=0;
	s32 action=0;
	s32 subaction=0;
	u32 keys=0;

	//Update
	strcpy(mMenuText[SAVESTATE_MENU_LOAD],"Load state");
	strcpy(mMenuText[SAVESTATE_MENU_SAVE],"Save state");
	strcpy(mMenuText[SAVESTATE_MENU_DELETE],"Delete state");
	strcpy(mMenuText[SAVESTATE_MENU_RETURN],"Back");
	sal_InputIgnore();

	while (!menuExit)
	{
		// Draw screen:
		menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
		RenderMenu("Save States", menuCount,menuSmooth,menufocus);
		sal_VideoFlip(1);

		keys=sal_InputPollRepeat();

		if (keys & INP_BUTTON_MENU_CANCEL)
		{
			while (keys)
			{
				// Draw screen:
				menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
				RenderMenu("Save States", menuCount,menuSmooth,menufocus);
				sal_VideoFlip(1);

				keys=sal_InputPoll();
			}
		
			menuExit=1;
		}
		else if (keys & INP_BUTTON_MENU_SELECT)
		{
			while (keys)
			{
				// Draw screen:
				menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
				RenderMenu("Save States", menuCount,menuSmooth,menufocus);
				sal_VideoFlip(1);

				keys=sal_InputPoll();
			}

			switch(menufocus)
			{
				case SAVESTATE_MENU_LOAD:
					subaction=SaveStateSelect(SAVESTATE_MODE_LOAD);
					if(subaction==100)
					{
						menuExit=1;
						action=100;
					}
					break;
				case SAVESTATE_MENU_SAVE:
					SaveStateSelect(SAVESTATE_MODE_SAVE);
					break;
				case SAVESTATE_MENU_DELETE:
					SaveStateSelect(SAVESTATE_MODE_DELETE);
					break;
				case SAVESTATE_MENU_RETURN:
					menuExit=1;
					break;
			}
		}
		else if ((keys & (SAL_INPUT_UP | SAL_INPUT_DOWN))
		      && (keys & (SAL_INPUT_UP | SAL_INPUT_DOWN)) != (SAL_INPUT_UP | SAL_INPUT_DOWN))
		{
			if (keys & SAL_INPUT_UP)
				menufocus--; // Up
			else if (keys & SAL_INPUT_DOWN)
				menufocus++; // Down

			if (menufocus>menuCount-1)
			{
				menufocus=0;
				menuSmooth=(menufocus<<8)-1;
			}
			else if (menufocus<0)
			{
				menufocus=menuCount-1;
				menuSmooth=(menufocus<<8)-1;
			}
		}

		usleep(10000);
	}
  sal_InputIgnore();
  return action;
}

void ShowCredits()
{
	s32 menuExit=0,menuCount=7,menufocus=0,menuSmooth=0;
	u32 keys=0;

	strcpy(mMenuText[0],"PocketSNES - built " __DATE__);
	strcpy(mMenuText[1],"-------------------------------------");
	strcpy(mMenuText[2],"Based on Snes9x version " VERSION /* snes9x.h */);
	strcpy(mMenuText[3],"PocketSNES created by Scott Ramsby");
	strcpy(mMenuText[4],"Initial port to the Dingoo by Reesy");
	strcpy(mMenuText[5],"Ported to OpenDingux by pcercuei");
	strcpy(mMenuText[6],"Optimisations and fixes by Nebuleon");

	sal_InputIgnore();
	while (!menuExit)
	{
		keys=sal_InputPollRepeat();

		if (keys & SAL_INPUT_UP) menufocus--; // Up
		if (keys & SAL_INPUT_DOWN) menufocus++; // Down

    
		if (keys&INP_BUTTON_MENU_CANCEL) menuExit=1;
    
		if (menufocus>menuCount-1)
		{
			menufocus=0;
			menuSmooth=(menufocus<<8)-1;
		}   
		else if (menufocus<0) 
		{
			menufocus=menuCount-1;
			menuSmooth=(menufocus<<8)-1;
		}

		// Draw screen:
		menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
		RenderMenu("Credits", menuCount,menuSmooth,menufocus);
		sal_VideoFlip(1);
		usleep(10000);
	}
  	sal_InputIgnore();
}

static 
void MainMenuUpdateText(s32 menu_index)
{
	switch(menu_index)
	{
		case MENU_STATE:
			strcpy(mMenuText[MENU_STATE],"Save states");
			break;

		case MENU_RESET_GAME:
			strcpy(mMenuText[MENU_RESET_GAME],"Reset game");
			break;

		case MENU_EXIT_APP:
			strcpy(mMenuText[MENU_EXIT_APP],"Exit PocketSNES");
			break;

		case MENU_CREDITS:
			strcpy(mMenuText[MENU_CREDITS],"Credits");
			break;

		case MENU_RETURN:
			strcpy(mMenuText[MENU_RETURN],"Return to game");
			break;

		case MENU_AUTO_SAVE_SRAM:
			sprintf(mMenuText[MENU_AUTO_SAVE_SRAM],
						"Save SRAM when changed:    %s",
						mMenuOptions->autoSaveSram ? " ON" : "OFF");
			break;

		case MENU_SOUND_SYNC:
			switch (mMenuOptions->soundSync)
			{
				case 0:
					strcpy(mMenuText[MENU_SOUND_SYNC], "Prefer fluid...          Video");
					break;
				case 1:
					strcpy(mMenuText[MENU_SOUND_SYNC], "Prefer fluid...      Vid & aud");
					break;
				default:
					strcpy(mMenuText[MENU_SOUND_SYNC], "Prefer fluid...          Audio");
					break;
			}

		case MENU_SOUND_ON:
			sprintf(mMenuText[MENU_SOUND_ON],
						"Sound:                     %s",
						mMenuOptions->soundEnabled ? " ON" : "OFF");
			break;
		
		case MENU_SOUND_RATE:		
			sprintf(mMenuText[MENU_SOUND_RATE],"Sound rate:              %5d",mMenuOptions->soundRate);
			break;

		case MENU_SOUND_STEREO:
			sprintf(mMenuText[MENU_SOUND_STEREO],
						"Stereo:                    %s",
						mMenuOptions->stereo ? " ON" : "OFF");
			break;

#if 0
		case MENU_CPU_SPEED:		
			sprintf(mMenuText[MENU_CPU_SPEED],"Cpu Speed:                  %d",mMenuOptions->cpuSpeed);
			break;
		
		case MENU_SOUND_VOL:
			sprintf(mMenuText[MENU_SOUND_VOL],"Volume:                     %d",mMenuOptions->volume);
			break;
#endif
		
		case MENU_FRAMESKIP: 
			switch(mMenuOptions->frameSkip)
			{
				case 0:
					strcpy(mMenuText[MENU_FRAMESKIP],
						"Frameskip:                AUTO");
					break;
				default:
					sprintf(mMenuText[MENU_FRAMESKIP],
						"Frameskip:                   %1d",mMenuOptions->frameSkip-1);
					break;
			}
			break;

		case MENU_FPS:
			switch(mMenuOptions->showFps)
			{
				case 0:
					strcpy(mMenuText[MENU_FPS],"Show FPS:                  OFF");
					break;
				case 1:
					strcpy(mMenuText[MENU_FPS],"Show FPS:                   ON");
					break;  
			}
			break;

		case MENU_FULLSCREEN:
			switch(mMenuOptions->fullScreen)
			{
				case 0:
					strcpy(mMenuText[MENU_FULLSCREEN],"Full screen:               OFF");
					break;
				case 1:
					strcpy(mMenuText[MENU_FULLSCREEN],"Full screen:              FAST");
					break;  
				case 2:
					strcpy(mMenuText[MENU_FULLSCREEN],"Full screen:            SMOOTH");
					break;  
				case 3:
					strcpy(mMenuText[MENU_FULLSCREEN],"Full screen:          HARDWARE");
					break;
			}
			break;
			
		case MENU_LOAD_GLOBAL_SETTINGS:
			strcpy(mMenuText[MENU_LOAD_GLOBAL_SETTINGS],"Load global settings");
			break;
			
		case MENU_SAVE_GLOBAL_SETTINGS:
			strcpy(mMenuText[MENU_SAVE_GLOBAL_SETTINGS],"Save global settings");
			break;
			
		case MENU_LOAD_CURRENT_SETTINGS:
			strcpy(mMenuText[MENU_LOAD_CURRENT_SETTINGS],"Load per-game settings");
			break;
		
		case MENU_SAVE_CURRENT_SETTINGS:
			strcpy(mMenuText[MENU_SAVE_CURRENT_SETTINGS],"Save per-game settings");
			break;

		case MENU_DELETE_CURRENT_SETTINGS:
			strcpy(mMenuText[MENU_DELETE_CURRENT_SETTINGS],"Delete per-game settings");
			break;

		case MENU_SAVE_SRAM:
			strcpy(mMenuText[MENU_SAVE_SRAM],"Save SRAM");
			break;

#ifndef NO_ROM_BROWSER
		case MENU_ROM_SELECT:
			strcpy(mMenuText[MENU_ROM_SELECT],"Select ROM");
			break;
#endif
	}
}

static
void MainMenuUpdateTextAll(void)
{
	MainMenuUpdateText(MENU_STATE);
	MainMenuUpdateText(MENU_RESET_GAME);
	MainMenuUpdateText(MENU_EXIT_APP);
	MainMenuUpdateText(MENU_RETURN);
//	MainMenuUpdateText(MENU_CPU_SPEED);
	MainMenuUpdateText(MENU_SOUND_ON);
	MainMenuUpdateText(MENU_SOUND_STEREO);
	MainMenuUpdateText(MENU_SOUND_RATE);
//	MainMenuUpdateText(MENU_SOUND_VOL);
	MainMenuUpdateText(MENU_FRAMESKIP);
	MainMenuUpdateText(MENU_FPS);
	MainMenuUpdateText(MENU_SOUND_SYNC);
	MainMenuUpdateText(MENU_FULLSCREEN);
	MainMenuUpdateText(MENU_LOAD_GLOBAL_SETTINGS);
	MainMenuUpdateText(MENU_SAVE_GLOBAL_SETTINGS);
	MainMenuUpdateText(MENU_LOAD_CURRENT_SETTINGS);
	MainMenuUpdateText(MENU_SAVE_CURRENT_SETTINGS);
	MainMenuUpdateText(MENU_DELETE_CURRENT_SETTINGS);
	MainMenuUpdateText(MENU_RETURN);
	MainMenuUpdateText(MENU_CREDITS);
	MainMenuUpdateText(MENU_AUTO_SAVE_SRAM);
	MainMenuUpdateText(MENU_SAVE_SRAM);
#ifndef NO_ROM_BROWSER
	MainMenuUpdateText(MENU_ROM_SELECT);
#endif
}

void MenuReloadOptions()
{
	if(mRomName[0]!=0)
	{
		//Load settings for game
		if (LoadMenuOptions(mSystemDir, mRomName, MENU_OPTIONS_EXT, (s8*)mMenuOptions, sizeof(struct MENU_OPTIONS), 0) == SAL_OK)
		{
			return;
		}
	}

	//Load global settings
	if(LoadMenuOptions(mSystemDir, MENU_OPTIONS_FILENAME, MENU_OPTIONS_EXT, (s8*)mMenuOptions, sizeof(struct MENU_OPTIONS), 0) == SAL_OK)
	{
		return;
	}

	DefaultMenuOptions();
}

/* FRF_PSRGB_V0117B_MENU_PROGDIR */
void MenuInit(const char *systemDir, struct MENU_OPTIONS *menuOptions)
{
	s8 filename[SAL_MAX_PATH];
	u16 *pix;
	s32 x;
	
	strcpy(mSystemDir,systemDir);
	mMenuOptions=menuOptions;

	if(LoadMenuOptions(mSystemDir, DEFAULT_ROM_DIR_FILENAME, DEFAULT_ROM_DIR_EXT,
                       mRomDir, SAL_MAX_PATH, 0)!=SAL_OK)
    {
        s32 psrgb_count=0;
        strcpy(mRomDir,systemDir);
        sal_DirectoryCombine(mRomDir,"ROMs");
        if(sal_DirectoryGetItemCount(mRomDir,&psrgb_count)!=SAL_OK)
            strcpy(mRomDir,systemDir);
    }

	pix=&mMenuBackground[0];
	for(x=0;x<SAL_SCREEN_WIDTH * SAL_SCREEN_HEIGHT;x++) *pix++=SAL_RGB(0,0,0);

	sal_ImageLoad("pocketsnes_bg.png", &mMenuBackground, SAL_SCREEN_WIDTH, SAL_SCREEN_HEIGHT);

	MenuReloadOptions();
}




/* FRF_PSRGB_V0127A_AMIGA_SAVESTATES
 *
 * Amiga-native persistent save states:
 *   PROGDIR:<ROM>.sv0 ... PROGDIR:<ROM>.sv9
 *
 * sal_DirectoryCombine() is mandatory here because it knows that Amiga
 * volume/assign roots ending in ':' must not gain an extra '/'.
 */
extern "C" u8 IntermediateScreen[];

static void PSRGBMakeStatePath(s8 *out,const char *leaf)
{
    if(!out) return;
    snprintf((char *)out,SAL_MAX_PATH,"PROGDIR:%s",leaf ? leaf : "");
    out[SAL_MAX_PATH-1]=0;
}

static void PSRGBRestoreCoreRenderTarget(void)
{
    GFX.Screen=(uint8 *)IntermediateScreen;
    GFX.Delta=(GFX.SubScreen-GFX.Screen)>>1;
}

extern "C" void S9xSaveSRAM(int showWarning);

s32 MenuRun(s8 *romName)
{
	s32 menuExit=0,menuCount=MENU_COUNT,menufocus=0,menuSmooth=0;
	s32 action=EVENT_NONE;
	s32 subaction=0;
	u32 keys=0;

	sal_CpuSpeedSet(MENU_NORMAL_CPU_SPEED);

	if(sal_StringCompare(mRomName,romName)!=0)
	{
		action=EVENT_LOAD_ROM;
		strcpy(mRomName,romName);
		return action;
	}

#if 0
	if((mMenuOptions->autoSaveSram) && (mRomName[0]!=0))
	{
		MenuMessageBox("Saving SRAM...","","",MENU_MESSAGE_BOX_MODE_MSG);
		S9xSaveSRAM(0);
	}
#endif

	MainMenuUpdateTextAll();
	sal_InputIgnore();

	while (!menuExit)
	{
		// Draw screen:
		menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
		RenderMenu("Main Menu", menuCount,menuSmooth,menufocus);
		sal_VideoFlip(1);

		keys=sal_InputPollRepeat();

		if (keys & INP_BUTTON_MENU_SELECT)
		{
			while (keys)
			{
				// Draw screen:
				menuSmooth=menuSmooth*7+(menufocus<<8); menuSmooth>>=3;
				RenderMenu("Main Menu", menuCount,menuSmooth,menufocus);
				sal_VideoFlip(1);

				keys=sal_InputPoll();

				usleep(10000);
			}

			switch(menufocus)
			{
#ifndef NO_ROM_BROWSER
				case MENU_ROM_SELECT:
					subaction=FileSelect();
					if (subaction==1)
					{
						action=EVENT_LOAD_ROM;
						strcpy(romName,mRomName);
						MenuReloadOptions();
						menuExit=1;
					}
					break;
#endif
				case MENU_LOAD_GLOBAL_SETTINGS:
					LoadMenuOptions(mSystemDir, MENU_OPTIONS_FILENAME, MENU_OPTIONS_EXT, (char*)mMenuOptions, sizeof(struct MENU_OPTIONS), 1);
					MainMenuUpdateTextAll();
					break;
				case MENU_SAVE_GLOBAL_SETTINGS:
					SaveMenuOptions(mSystemDir, MENU_OPTIONS_FILENAME, MENU_OPTIONS_EXT, (char*)mMenuOptions, sizeof(struct MENU_OPTIONS), 1);
					break;

				case MENU_LOAD_CURRENT_SETTINGS:
					if(mRomName[0]!=0)
					{
						LoadMenuOptions(mSystemDir, mRomName, MENU_OPTIONS_EXT, (char*)mMenuOptions, sizeof(struct MENU_OPTIONS), 1);

						MainMenuUpdateTextAll();
					}
					break;
				case MENU_SAVE_CURRENT_SETTINGS:
					if(mRomName[0]!=0)
					{
						SaveMenuOptions(mSystemDir, mRomName, MENU_OPTIONS_EXT, (char*)mMenuOptions, sizeof(struct MENU_OPTIONS), 1);
					}
					break;

				case MENU_DELETE_CURRENT_SETTINGS:
					if(mRomName[0]!=0)
					{
						DeleteMenuOptions(mSystemDir, mRomName, MENU_OPTIONS_EXT, 1);
					}
					break;

				case MENU_STATE:
					if(mRomName[0]!=0)
					{
						subaction=SaveStateMenu();
						if (subaction==100)
						{
							action=EVENT_RUN_ROM;
							menuExit=1;
						}
					}
					MainMenuUpdateTextAll();
					break;

				case MENU_SAVE_SRAM:
					if(mRomName[0]!=0)
					{
						MenuMessageBox("","","Saving SRAM...",MENU_MESSAGE_BOX_MODE_MSG);
						S9xSaveSRAM(1);
					}
					break;

				case MENU_CREDITS:
					ShowCredits();
					MainMenuUpdateTextAll();
					break;

				case MENU_RESET_GAME:
					if(mRomName[0]!=0)
					{
						action=EVENT_RESET_ROM;
						menuExit=1;
					}
					break;
				case MENU_RETURN:
					if(mRomName[0]!=0)
					{
						action=EVENT_RUN_ROM;
						menuExit=1;
					}
					break;
				case MENU_EXIT_APP:
					action=EVENT_EXIT_APP;
					menuExit=1;
					break;
				
			}
		}
		else if (keys & INP_BUTTON_MENU_CANCEL)
		{
			if(mRomName[0]!=0)
			{
				action=EVENT_RUN_ROM;
				menuExit=1;
			}
		}
		else if ((keys & (SAL_INPUT_UP | SAL_INPUT_DOWN))
		      && (keys & (SAL_INPUT_UP | SAL_INPUT_DOWN)) != (SAL_INPUT_UP | SAL_INPUT_DOWN))
		{
			if (keys & SAL_INPUT_UP)
				menufocus--; // Up
			else if (keys & SAL_INPUT_DOWN)
				menufocus++; // Down

			if (menufocus>menuCount-1)
			{
				menufocus=0;
				menuSmooth=(menufocus<<8)-1;
			}
			else if (menufocus<0)
			{
				menufocus=menuCount-1;
				menuSmooth=(menufocus<<8)-1;
			}
		}
		else if ((keys & (SAL_INPUT_LEFT | SAL_INPUT_RIGHT))
		      && (keys & (SAL_INPUT_LEFT | SAL_INPUT_RIGHT)) != (SAL_INPUT_LEFT | SAL_INPUT_RIGHT))
		{
			switch(menufocus)
			{
				case MENU_SOUND_ON:
					mMenuOptions->soundEnabled^=1;
					MainMenuUpdateText(MENU_SOUND_ON);
					break;

				case MENU_SOUND_STEREO:
					mMenuOptions->stereo^=1;
					MainMenuUpdateText(MENU_SOUND_STEREO);
					break;

				case MENU_AUTO_SAVE_SRAM:
					mMenuOptions->autoSaveSram^=1;
					MainMenuUpdateText(MENU_AUTO_SAVE_SRAM);
					break;

				case MENU_SOUND_SYNC:
					if (keys & SAL_INPUT_RIGHT)
					{
						mMenuOptions->soundSync = (mMenuOptions->soundSync + 1) % 3;
					}
					else
					{
						if (mMenuOptions->soundSync == 0)
							mMenuOptions->soundSync = 2;
						else
							mMenuOptions->soundSync--;
					}
					MainMenuUpdateText(MENU_SOUND_SYNC);
					break;

#if 0
				case MENU_CPU_SPEED:
					
					if (keys & SAL_INPUT_RIGHT)
					{
						if(keys&INP_BUTTON_MENU_SELECT)
						{
							mMenuOptions->cpuSpeed=sal_CpuSpeedNextFast(mMenuOptions->cpuSpeed);
						}
						else
						{
							mMenuOptions->cpuSpeed=sal_CpuSpeedNext(mMenuOptions->cpuSpeed);
						}	
					}
					else
					{
						if(keys&INP_BUTTON_MENU_SELECT)
						{
							mMenuOptions->cpuSpeed=sal_CpuSpeedPreviousFast(mMenuOptions->cpuSpeed);
						}
						else
						{
							mMenuOptions->cpuSpeed=sal_CpuSpeedPrevious(mMenuOptions->cpuSpeed);
						}
					}
					MainMenuUpdateText(MENU_CPU_SPEED);
					break;
#endif

				case MENU_SOUND_RATE:
					if (keys & SAL_INPUT_RIGHT)
					{
						mMenuOptions->soundRate=sal_AudioRateNext(mMenuOptions->soundRate);	
					}
					else
					{
						mMenuOptions->soundRate=sal_AudioRatePrevious(mMenuOptions->soundRate);
					}
					MainMenuUpdateText(MENU_SOUND_RATE);
					break;

#if 0
				case MENU_SOUND_VOL:
					if (keys & SAL_INPUT_RIGHT)
					{
						mMenuOptions->volume+=1;
						if(mMenuOptions->volume>31) mMenuOptions->volume=0;
					}
					else
					{
						mMenuOptions->volume-=1;
						if(mMenuOptions->volume>31) mMenuOptions->volume=31;

					}
					MainMenuUpdateText(MENU_SOUND_VOL);
					break;
#endif

				case MENU_FRAMESKIP:
					if (keys & SAL_INPUT_RIGHT)
					{
						mMenuOptions->frameSkip++;
						if(mMenuOptions->frameSkip>6) mMenuOptions->frameSkip=0;
					}
					else
					{
						mMenuOptions->frameSkip--;
						if(mMenuOptions->frameSkip>6) mMenuOptions->frameSkip=6;
					}
					MainMenuUpdateText(MENU_FRAMESKIP);
					break;

				case MENU_FPS:
					mMenuOptions->showFps^=1;
					MainMenuUpdateText(MENU_FPS);
					break;

				case MENU_FULLSCREEN:
					if (keys & SAL_INPUT_RIGHT)
					{
						mMenuOptions->fullScreen = (mMenuOptions->fullScreen + 1) % 4;
					}
					else
					{
						if (mMenuOptions->fullScreen == 0)
							mMenuOptions->fullScreen = 3;
						else
							mMenuOptions->fullScreen--;
					}
					MainMenuUpdateText(MENU_FULLSCREEN);
					break;
			}
		}

		usleep(10000);
	}
	
  sal_InputWaitForRelease();

  return action;
}



