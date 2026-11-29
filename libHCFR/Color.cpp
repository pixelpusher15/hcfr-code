/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2007 Association Homecinema Francophone.  All rights reserved.
/////////////////////////////////////////////////////////////////////////////
//
//  This file is subject to the terms of the GNU General Public License as
//  published by the Free Software Foundation.  A copy of this license is
//  included with this software distribution in the file COPYING.htm. If you
//  do not have a copy, you may obtain a copy by writing to the Free
//  Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
//
//  This software is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details
/////////////////////////////////////////////////////////////////////////////
//  Author(s):
//	François-Xavier CHABOUD
//  Georges GALLERAND
/////////////////////////////////////////////////////////////////////////////
//  Modifications:
//  Jérôme Duquennoy -> made OS agnostic
//    ASSERT -> assert
//    CRITICAL_SECTION -> pthreads mutex
//    CString -> std::string
//      CString.LoadString -> string passée en argument
//    BOOL, FALSE, TRUE -> bool, false, true
//    const added to the param of the copy constructor
//    GetColorReference linked to global app var -> replaced by arguments in impacted functions

#include "Color.h"
#include "ArchiveExtension.h"
#include "ArchiveTags.h"
#include "Endianness.h"
#include "CriticalSection.h"
#include "LockWhileInScope.h"
#include "DeltaEITP.h"
#include <math.h>
#include <assert.h>
#include <stdexcept>
#include <sstream>

// critical section to be used in this file to
// ensure config matrices don't get changed mid-calculation
static CriticalSection m_matrixSection;

/*
 *      Name:   XYZtoCorColorTemp.c
 *
 *      Author: Bruce Justin Lindbloom
 *
 *      Copyright (c) 2003 Bruce Justin Lindbloom. All rights reserved.
 *
 *      Input:  xyz = pointer to the input array of X, Y and Z color components (in that order).
 *              temp = pointer to where the computed correlated color temperature should be placed.
 *
 *      Output: *temp = correlated color temperature, if successful.
 *                    = unchanged if unsuccessful.
 *
 *      Return: 0 if successful, else -1.
 *
 *      Description:
 *              This is an implementation of Robertson's method of computing the correlated color
 *              temperature of an XYZ color. It can compute correlated color temperatures in the
 *              range [1666.7K, infinity].
 *
 *      Reference:
 *              "Color Science: Concepts and Methods, Quantitative Data and Formulae", Second Edition,
 *              Gunter Wyszecki and W. S. Stiles, John Wiley & Sons, 1982, pp. 227, 228.
 */

#include <float.h>
#include <math.h>
                        
/* LERP(a,b,c) = linear interpolation macro, is 'a' when c == 0.0 and 'b' when c == 1.0 */
#define LERP(a,b,c)     (((b) - (a)) * (c) + (a))

typedef struct UVT {
        double  u;
        double  v;
        double  t;
} UVT;

typedef struct EOTF {
        double  x;
        double  y;
} EOTF;

double rt[31] = {       /* reciprocal temperature (K) */
         DBL_MIN,  10.0e-6,  20.0e-6,  30.0e-6,  40.0e-6,  50.0e-6,
         60.0e-6,  70.0e-6,  80.0e-6,  90.0e-6, 100.0e-6, 125.0e-6,
        150.0e-6, 175.0e-6, 200.0e-6, 225.0e-6, 250.0e-6, 275.0e-6,
        300.0e-6, 325.0e-6, 350.0e-6, 375.0e-6, 400.0e-6, 425.0e-6,
        450.0e-6, 475.0e-6, 500.0e-6, 525.0e-6, 550.0e-6, 575.0e-6,
        600.0e-6
};
UVT uvt[31] = {
        {0.18006, 0.26352, -0.24341},
        {0.18066, 0.26589, -0.25479},
        {0.18133, 0.26846, -0.26876},
        {0.18208, 0.27119, -0.28539},
        {0.18293, 0.27407, -0.30470},
        {0.18388, 0.27709, -0.32675},
        {0.18494, 0.28021, -0.35156},
        {0.18611, 0.28342, -0.37915},
        {0.18740, 0.28668, -0.40955},
        {0.18880, 0.28997, -0.44278},
        {0.19032, 0.29326, -0.47888},
        {0.19462, 0.30141, -0.58204},
        {0.19962, 0.30921, -0.70471},
        {0.20525, 0.31647, -0.84901},
        {0.21142, 0.32312, -1.0182},
        {0.21807, 0.32909, -1.2168},
        {0.22511, 0.33439, -1.4512},
        {0.23247, 0.33904, -1.7298},
        {0.24010, 0.34308, -2.0637},
        {0.24702, 0.34655, -2.4681},
        {0.25591, 0.34951, -2.9641},
        {0.26400, 0.35200, -3.5814},
        {0.27218, 0.35407, -4.3633},
        {0.28039, 0.35577, -5.3762},
        {0.28863, 0.35714, -6.7262},
        {0.29685, 0.35823, -8.5955},
        {0.30505, 0.35907, -11.324},
        {0.31320, 0.35968, -15.628},
        {0.32129, 0.36011, -23.325},
        {0.32931, 0.36038, -40.770},
        {0.33724, 0.36051, -116.45}
};

EOTF DV_500_EOTF[220] = {
{	0	,	0.005	},
{	0.00456621	,	0.005	},
{	0.00913242	,	0.005	},
{	0.01369863	,	0.005	},
{	0.01826484	,	0.006	},
{	0.02283105	,	0.008	},
{	0.02739726	,	0.011	},
{	0.03196347	,	0.014	},
{	0.03652968	,	0.018	},
{	0.04109589	,	0.023	},
{	0.0456621	,	0.029	},
{	0.050228311	,	0.036	},
{	0.054794521	,	0.043	},
{	0.059360731	,	0.052	},
{	0.063926941	,	0.061	},
{	0.068493151	,	0.072	},
{	0.073059361	,	0.084	},
{	0.077625571	,	0.099	},
{	0.082191781	,	0.115	},
{	0.086757991	,	0.133	},
{	0.091324201	,	0.152	},
{	0.095890411	,	0.172	},
{	0.100456621	,	0.194	},
{	0.105022831	,	0.218	},
{	0.109589041	,	0.243	},
{	0.114155251	,	0.27	},
{	0.118721461	,	0.299	},
{	0.123287671	,	0.334	},
{	0.127853881	,	0.373	},
{	0.132420091	,	0.414	},
{	0.136986301	,	0.458	},
{	0.141552511	,	0.504	},
{	0.146118721	,	0.553	},
{	0.150684932	,	0.604	},
{	0.155251142	,	0.658	},
{	0.159817352	,	0.715	},
{	0.164383562	,	0.774	},
{	0.168949772	,	0.842	},
{	0.173515982	,	0.92	},
{	0.178082192	,	1.001	},
{	0.182648402	,	1.087	},
{	0.187214612	,	1.176	},
{	0.191780822	,	1.27	},
{	0.196347032	,	1.368	},
{	0.200913242	,	1.469	},
{	0.205479452	,	1.575	},
{	0.210045662	,	1.685	},
{	0.214611872	,	1.808	},
{	0.219178082	,	1.949	},
{	0.223744292	,	2.096	},
{	0.228310502	,	2.25	},
{	0.232876712	,	2.409	},
{	0.237442922	,	2.574	},
{	0.242009132	,	2.745	},
{	0.246575342	,	2.923	},
{	0.251141553	,	3.106	},
{	0.255707763	,	3.295	},
{	0.260273973	,	3.505	},
{	0.264840183	,	3.745	},
{	0.269406393	,	3.994	},
{	0.273972603	,	4.251	},
{	0.278538813	,	4.518	},
{	0.283105023	,	4.793	},
{	0.287671233	,	5.077	},
{	0.292237443	,	5.369	},
{	0.296803653	,	5.67	},
{	0.301369863	,	5.98	},
{	0.305936073	,	6.319	},
{	0.310502283	,	6.707	},
{	0.315068493	,	7.107	},
{	0.319634703	,	7.52	},
{	0.324200913	,	7.944	},
{	0.328767123	,	8.38	},
{	0.333333333	,	8.831	},
{	0.337899543	,	9.291	},
{	0.342465753	,	9.764	},
{	0.347031963	,	10.249	},
{	0.351598174	,	10.77	},
{	0.356164384	,	11.37	},
{	0.360730594	,	11.99	},
{	0.365296804	,	12.625	},
{	0.369863014	,	13.275	},
{	0.374429224	,	13.943	},
{	0.378995434	,	14.629	},
{	0.383561644	,	15.331	},
{	0.388127854	,	16.048	},
{	0.392694064	,	16.782	},
{	0.397260274	,	17.533	},
{	0.401826484	,	18.43	},
{	0.406392694	,	19.352	},
{	0.410958904	,	20.297	},
{	0.415525114	,	21.268	},
{	0.420091324	,	22.256	},
{	0.424657534	,	23.268	},
{	0.429223744	,	24.298	},
{	0.433789954	,	25.354	},
{	0.438356164	,	26.428	},
{	0.442922374	,	27.524	},
{	0.447488584	,	28.723	},
{	0.452054795	,	30.062	},
{	0.456621005	,	31.426	},
{	0.461187215	,	32.82	},
{	0.465753425	,	34.242	},
{	0.470319635	,	35.693	},
{	0.474885845	,	37.17	},
{	0.479452055	,	38.674	},
{	0.484018265	,	40.203	},
{	0.488584475	,	41.759	},
{	0.493150685	,	43.336	},
{	0.497716895	,	45.077	},
{	0.502283105	,	46.997	},
{	0.506849315	,	48.949	},
{	0.511415525	,	50.934	},
{	0.515981735	,	52.953	},
{	0.520547945	,	55.011	},
{	0.525114155	,	57.093	},
{	0.529680365	,	59.215	},
{	0.534246575	,	61.361	},
{	0.538812785	,	63.538	},
{	0.543378995	,	65.744	},
{	0.547945205	,	67.989	},
{	0.552511416	,	70.652	},
{	0.557077626	,	73.353	},
{	0.561643836	,	76.094	},
{	0.566210046	,	78.87	},
{	0.570776256	,	81.689	},
{	0.575342466	,	84.548	},
{	0.579908676	,	87.437	},
{	0.584474886	,	90.369	},
{	0.589041096	,	93.336	},
{	0.593607306	,	96.326	},
{	0.598173516	,	99.352	},
{	0.602739726	,	102.406	},
{	0.607305936	,	105.905	},
{	0.611872146	,	109.579	},
{	0.616438356	,	113.285	},
{	0.621004566	,	117.056	},
{	0.625570776	,	120.841	},
{	0.630136986	,	124.685	},
{	0.634703196	,	128.565	},
{	0.639269406	,	132.463	},
{	0.643835616	,	136.416	},
{	0.648401826	,	140.395	},
{	0.652968037	,	144.418	},
{	0.657534247	,	148.462	},
{	0.662100457	,	152.54	},
{	0.666666667	,	156.965	},
{	0.671232877	,	161.834	},
{	0.675799087	,	166.738	},
{	0.680365297	,	171.674	},
{	0.684931507	,	176.667	},
{	0.689497717	,	181.693	},
{	0.694063927	,	186.77	},
{	0.698630137	,	191.848	},
{	0.703196347	,	196.995	},
{	0.707762557	,	202.147	},
{	0.712328767	,	207.324	},
{	0.716894977	,	212.565	},
{	0.721461187	,	217.806	},
{	0.726027397	,	223.073	},
{	0.730593607	,	228.363	},
{	0.735159817	,	234.261	},
{	0.739726027	,	240.559	},
{	0.744292237	,	246.876	},
{	0.748858447	,	253.219	},
{	0.753424658	,	259.602	},
{	0.757990868	,	266.024	},
{	0.762557078	,	272.451	},
{	0.767123288	,	278.925	},
{	0.771689498	,	285.393	},
{	0.776255708	,	291.93	},
{	0.780821918	,	298.45	},
{	0.785388128	,	304.974	},
{	0.789954338	,	311.546	},
{	0.794520548	,	318.117	},
{	0.799086758	,	324.719	},
{	0.803652968	,	331.285	},
{	0.808219178	,	337.921	},
{	0.812785388	,	345.288	},
{	0.817351598	,	353.083	},
{	0.821917808	,	360.911	},
{	0.826484018	,	368.748	},
{	0.831050228	,	376.64	},
{	0.835616438	,	384.483	},
{	0.840182648	,	392.37	},
{	0.844748858	,	400.24	},
{	0.849315068	,	408.153	},
{	0.853881279	,	416.038	},
{	0.858447489	,	423.924	},
{	0.863013699	,	431.816	},
{	0.867579909	,	439.725	},
{	0.872146119	,	447.585	},
{	0.876712329	,	455.515	},
{	0.881278539	,	463.335	},
{	0.885844749	,	471.225	},
{	0.890410959	,	479.11	},
{	0.894977169	,	486.918	},
{	0.899543379	,	494.779	},
{	0.904109589	,	500.072	},
{	0.908675799	,	500.072	},
{	0.913242009	,	500.072	},
{	0.917808219	,	500.072	},
{	0.922374429	,	500.072	},
{	0.926940639	,	500.072	},
{	0.931506849	,	500.072	},
{	0.936073059	,	500.072	},
{	0.940639269	,	500.072	},
{	0.945205479	,	500.072	},
{	0.949771689	,	500.072	},
{	0.9543379	,	500.072	},
{	0.95890411	,	500.072	},
{	0.96347032	,	500.072	},
{	0.96803653	,	500.072	},
{	0.97260274	,	500.072	},
{	0.97716895	,	500.072	},
{	0.98173516	,	500.072	},
{	0.98630137	,	500.072	},
{	0.99086758	,	500.072	},
{	0.99543379	,	500.072	},
{	1.0	,	500.072	}
};

EOTF DV_400_EOTF[220] = {
{	0	,	0.005	},
{	0.00456621	,	0.005	},
{	0.00913242	,	0.005	},
{	0.01369863	,	0.005	},
{	0.01826484	,	0.006	},
{	0.02283105	,	0.008	},
{	0.02739726	,	0.01	},
{	0.03196347	,	0.013	},
{	0.03652968	,	0.017	},
{	0.04109589	,	0.022	},
{	0.0456621	,	0.027	},
{	0.050228311	,	0.033	},
{	0.054794521	,	0.041	},
{	0.059360731	,	0.049	},
{	0.063926941	,	0.057	},
{	0.068493151	,	0.067	},
{	0.073059361	,	0.078	},
{	0.077625571	,	0.092	},
{	0.082191781	,	0.107	},
{	0.086757991	,	0.124	},
{	0.091324201	,	0.142	},
{	0.095890411	,	0.161	},
{	0.100456621	,	0.182	},
{	0.105022831	,	0.204	},
{	0.109589041	,	0.228	},
{	0.114155251	,	0.253	},
{	0.118721461	,	0.28	},
{	0.123287671	,	0.313	},
{	0.127853881	,	0.35	},
{	0.132420091	,	0.388	},
{	0.136986301	,	0.429	},
{	0.141552511	,	0.472	},
{	0.146118721	,	0.518	},
{	0.150684932	,	0.566	},
{	0.155251142	,	0.617	},
{	0.159817352	,	0.67	},
{	0.164383562	,	0.725	},
{	0.168949772	,	0.793	},
{	0.173515982	,	0.865	},
{	0.178082192	,	0.942	},
{	0.182648402	,	1.022	},
{	0.187214612	,	1.105	},
{	0.191780822	,	1.193	},
{	0.196347032	,	1.284	},
{	0.200913242	,	1.379	},
{	0.205479452	,	1.477	},
{	0.210045662	,	1.58	},
{	0.214611872	,	1.706	},
{	0.219178082	,	1.838	},
{	0.223744292	,	1.975	},
{	0.228310502	,	2.117	},
{	0.232876712	,	2.265	},
{	0.237442922	,	2.418	},
{	0.242009132	,	2.577	},
{	0.246575342	,	2.742	},
{	0.251141553	,	2.912	},
{	0.255707763	,	3.095	},
{	0.260273973	,	3.31	},
{	0.264840183	,	3.532	},
{	0.269406393	,	3.762	},
{	0.273972603	,	4	},
{	0.278538813	,	4.246	},
{	0.283105023	,	4.499	},
{	0.287671233	,	4.761	},
{	0.292237443	,	5.031	},
{	0.296803653	,	5.308	},
{	0.301369863	,	5.617	},
{	0.305936073	,	5.962	},
{	0.310502283	,	6.319	},
{	0.315068493	,	6.686	},
{	0.319634703	,	7.064	},
{	0.324200913	,	7.453	},
{	0.328767123	,	7.853	},
{	0.333333333	,	8.264	},
{	0.337899543	,	8.686	},
{	0.342465753	,	9.119	},
{	0.347031963	,	9.606	},
{	0.351598174	,	10.14	},
{	0.356164384	,	10.688	},
{	0.360730594	,	11.251	},
{	0.365296804	,	11.827	},
{	0.369863014	,	12.421	},
{	0.374429224	,	13.026	},
{	0.378995434	,	13.646	},
{	0.383561644	,	14.281	},
{	0.388127854	,	14.931	},
{	0.392694064	,	15.654	},
{	0.397260274	,	16.448	},
{	0.401826484	,	17.262	},
{	0.406392694	,	18.092	},
{	0.410958904	,	18.943	},
{	0.415525114	,	19.811	},
{	0.420091324	,	20.698	},
{	0.424657534	,	21.604	},
{	0.429223744	,	22.525	},
{	0.433789954	,	23.466	},
{	0.438356164	,	24.459	},
{	0.442922374	,	25.599	},
{	0.447488584	,	26.763	},
{	0.452054795	,	27.95	},
{	0.456621005	,	29.161	},
{	0.461187215	,	30.398	},
{	0.465753425	,	31.654	},
{	0.470319635	,	32.932	},
{	0.474885845	,	34.231	},
{	0.479452055	,	35.55	},
{	0.484018265	,	36.895	},
{	0.488584475	,	38.366	},
{	0.493150685	,	39.984	},
{	0.497716895	,	41.63	},
{	0.502283105	,	43.305	},
{	0.506849315	,	44.999	},
{	0.511415525	,	46.725	},
{	0.515981735	,	48.477	},
{	0.520547945	,	50.256	},
{	0.525114155	,	52.06	},
{	0.529680365	,	53.884	},
{	0.534246575	,	55.731	},
{	0.538812785	,	57.653	},
{	0.543378995	,	59.866	},
{	0.547945205	,	62.111	},
{	0.552511416	,	64.384	},
{	0.557077626	,	66.691	},
{	0.561643836	,	69.02	},
{	0.566210046	,	71.382	},
{	0.570776256	,	73.773	},
{	0.575342466	,	76.19	},
{	0.579908676	,	78.631	},
{	0.584474886	,	81.095	},
{	0.589041096	,	83.59	},
{	0.593607306	,	86.093	},
{	0.598173516	,	89.051	},
{	0.602739726	,	92.035	},
{	0.607305936	,	95.057	},
{	0.611872146	,	98.114	},
{	0.616438356	,	101.201	},
{	0.621004566	,	104.315	},
{	0.625570776	,	107.454	},
{	0.630136986	,	110.605	},
{	0.634703196	,	113.804	},
{	0.639269406	,	117.004	},
{	0.643835616	,	120.248	},
{	0.648401826	,	123.501	},
{	0.652968037	,	126.768	},
{	0.657534247	,	130.414	},
{	0.662100457	,	134.281	},
{	0.666666667	,	138.175	},
{	0.671232877	,	142.117	},
{	0.675799087	,	146.056	},
{	0.680365297	,	150.031	},
{	0.684931507	,	154.044	},
{	0.689497717	,	158.047	},
{	0.694063927	,	162.098	},
{	0.698630137	,	166.149	},
{	0.703196347	,	170.221	},
{	0.707762557	,	174.309	},
{	0.712328767	,	178.414	},
{	0.716894977	,	182.537	},
{	0.721461187	,	186.668	},
{	0.726027397	,	191.226	},
{	0.730593607	,	196.079	},
{	0.735159817	,	200.932	},
{	0.739726027	,	205.839	},
{	0.744292237	,	210.74	},
{	0.748858447	,	215.666	},
{	0.753424658	,	220.604	},
{	0.757990868	,	225.551	},
{	0.762557078	,	230.505	},
{	0.767123288	,	235.459	},
{	0.771689498	,	240.411	},
{	0.776255708	,	245.398	},
{	0.780821918	,	250.382	},
{	0.785388128	,	255.349	},
{	0.789954338	,	260.337	},
{	0.794520548	,	265.302	},
{	0.799086758	,	270.281	},
{	0.803652968	,	275.269	},
{	0.808219178	,	281.071	},
{	0.812785388	,	286.918	},
{	0.817351598	,	292.744	},
{	0.821917808	,	298.56	},
{	0.826484018	,	304.374	},
{	0.831050228	,	310.215	},
{	0.835616438	,	316.002	},
{	0.840182648	,	321.82	},
{	0.844748858	,	327.608	},
{	0.849315068	,	333.422	},
{	0.853881279	,	339.204	},
{	0.858447489	,	344.986	},
{	0.863013699	,	350.761	},
{	0.867579909	,	356.477	},
{	0.872146119	,	362.232	},
{	0.876712329	,	367.968	},
{	0.881278539	,	373.642	},
{	0.885844749	,	379.336	},
{	0.890410959	,	385.006	},
{	0.894977169	,	390.656	},
{	0.899543379	,	396.284	},
{	0.904109589	,	400.015	},
{	0.908675799	,	400.015	},
{	0.913242009	,	400.015	},
{	0.917808219	,	400.015	},
{	0.922374429	,	400.015	},
{	0.926940639	,	400.015	},
{	0.931506849	,	400.015	},
{	0.936073059	,	400.015	},
{	0.940639269	,	400.015	},
{	0.945205479	,	400.015	},
{	0.949771689	,	400.015	},
{	0.9543379	,	400.015	},
{	0.95890411	,	400.015	},
{	0.96347032	,	400.015	},
{	0.96803653	,	400.015	},
{	0.97260274	,	400.015	},
{	0.97716895	,	400.015	},
{	0.98173516	,	400.015	},
{	0.98630137	,	400.015	},
{	0.99086758	,	400.015	},
{	0.99543379	,	400.015	},
{	1	,	400.015	}
};

std::vector<double> BT2390x,BT2390y;

double m_HDRRefLevel = 1.0 / 94.37844 * 10000.; // 50.23% 8-bit level 126 (504) input luminance
double Scale = 10000.;

int XYZtoCorColorTemp(double *xyz, double *temp)
{
        double us, vs, p, di, dm;
        int i;


        if ((xyz[0] < 1.0e-20) && (xyz[1] < 1.0e-20) && (xyz[2] < 1.0e-20))
                return(-1);     /* protect against possible divide-by-zero failure */
        us = (4.0 * xyz[0]) / (xyz[0] + 15.0 * xyz[1] + 3.0 * xyz[2]);
        vs = (6.0 * xyz[1]) / (xyz[0] + 15.0 * xyz[1] + 3.0 * xyz[2]);
        dm = 0.0;
        for (i = 0; i < 31; i++) {
                di = (vs - uvt[i].v) - uvt[i].t * (us - uvt[i].u);
                if ((i > 0) && (((di < 0.0) && (dm >= 0.0)) || ((di >= 0.0) && (dm < 0.0))))
                        break;  /* found lines bounding (us, vs) : i-1 and i */
                dm = di;
        }
        if (i == 31)
                return(-1);     /* bad XYZ input, color temp would be less than minimum of 1666.7 degrees, or too far towards blue */
        di = di / sqrt(1.0 + uvt[i    ].t * uvt[i    ].t);
        dm = dm / sqrt(1.0 + uvt[i - 1].t * uvt[i - 1].t);
        p = dm / (dm - di);     /* p = interpolation parameter, 0.0 : i-1, 1.0 : i */
        p = 1.0 / (LERP(rt[i - 1], rt[i], p));
        *temp = p;
        return(0);      /* success */
}

///////////////////////////////////////////////////////////////////
// Color references
///////////////////////////////////////////////////////////////////

ColorXYZ illuminantA(ColorxyY(0.447593,0.407539));
ColorXYZ illuminantB(ColorxyY(0.348483,0.351747));
ColorXYZ illuminantC(ColorxyY(0.310115,0.316311));
ColorXYZ illuminantE(ColorxyY(0.333334,0.333333));
ColorXYZ illuminantD50(ColorxyY(0.345669,0.358496));
ColorXYZ illuminantD55(ColorxyY(0.332406,0.347551));
ColorXYZ illuminantD65(ColorxyY(0.312712,0.329008));
ColorXYZ illuminantD75(ColorxyY(0.299023,0.314963));
ColorXYZ illuminantD93(ColorxyY(0.284863,0.293221));
//ColorXYZ illuminantDCI(ColorxyY(0.333,0.334));//check this
ColorXYZ illuminantDCI(ColorxyY(0.314,0.351));

//initialize manual colors
ColorxyY primariesPAL[3] =	{	ColorxyY(0.6400, 0.3300),
								ColorxyY(0.2900, 0.6000),
								ColorxyY(0.1500, 0.0600) };

ColorxyY primariesRec601[3] ={	ColorxyY(0.6300, 0.3400),
								ColorxyY(0.3100, 0.5950),
								ColorxyY(0.1550, 0.0700) };

ColorxyY primariesRec709[3] ={	ColorxyY(0.6400, 0.3300),
								ColorxyY(0.3000, 0.6000),
								ColorxyY(0.1500, 0.0600) };

ColorxyY primariesP3[3] = {		ColorxyY(0.6800, 0.3200),
								ColorxyY(0.265, 0.6900),
								ColorxyY(0.1500, 0.0600) };

ColorxyY primaries2020[3] ={	ColorxyY(0.708, 0.292),
								ColorxyY(0.170, 0.797),
								ColorxyY(0.131, 0.046) };

ColorxyY primariesRec709a[3] ={	ColorxyY(0.5575, 0.3298), //75% sat/lum Rec709 w/2.2 gamma
								ColorxyY(0.3032, 0.5313),
								ColorxyY(0.1911, 0.1279) };

//optimized for plasma
ColorxyY primariesCC6[3] ={	ColorxyY(0.625, 0.330), 
								ColorxyY(0.303, 0.533),
								ColorxyY(0.245, 0.217)};

/* The 75% saturation 75% amplitude and color checker xy locations are calculated 
assuming gamma=2.2, starting with the follow triplets from the GCD disk, and then used as pseudo-primaries/secondaries

75% (16-235)
	R	G	B	Y	C	M
R'	165	77	58	180	95	156
G'	60	176	58	180	176	80
B'	60	77	126	88	176	156

CC6 (16-235)
	R	G	B	Y	C	M
R'	182	97	93	80	152	213
G'	145	121	108	95	176	154
B'	128	150	73	156	71	55

*/


Matrix ComputeRGBtoXYZMatrix(Matrix primariesChromacities,Matrix whiteChromacity)
{
	// Compute RGB to XYZ matrix
	Matrix coefJ(0.0,3,1);
	coefJ=primariesChromacities.GetInverse();

	coefJ=coefJ*whiteChromacity;

	Matrix scaling(0.0,3,3);
	scaling(0,0)=coefJ(0,0)/whiteChromacity(1,0);
	scaling(1,1)=coefJ(1,0)/whiteChromacity(1,0);
	scaling(2,2)=coefJ(2,0)/whiteChromacity(1,0);

	Matrix m=primariesChromacities*scaling;
	return m;
}

CColorReference::CColorReference(ColorStandard aColorStandard, WhiteTarget aWhiteTarget, double aGamma, string	strModified, ColorXYZ c_whiteColor, ColorxyY c_redColor, ColorxyY c_greenColor, ColorxyY c_blueColor)
{
	m_standard = aColorStandard;
    ColorxyY* primaries = primariesRec601;

	switch(aColorStandard)
	{
		case CUSTOM:
		{
			standardName="CUSTOM";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
			primaries[0] = c_redColor.isValid()?c_redColor:primariesRec709[0];
			primaries[1] = c_greenColor.isValid()?c_greenColor:primariesRec709[1];
			primaries[2] = c_blueColor.isValid()?c_blueColor:primariesRec709[2];
			break;
		}
		case PALSECAM:
		{
			standardName="PAL/SECAM";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesPAL;
			break;
		}
		case SDTV:
		{
			standardName="SDTV Rec601";
			whiteColor=illuminantD65;
			m_white=D65;
			whiteName="D65";
            primaries = primariesRec601;
			break;
		}
		case UHDTV:
		{
			standardName="UHDTV DCI-P3/D65";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesP3;
			break;
		}
		case UHDTV2:
		{
			standardName="UHDTV Rec2020";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primaries2020;
			break;
		}
		case UHDTV3:
		{
			standardName="UHDTV P3 in Rec2020";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesP3;
			break;
		}
		case UHDTV4:
		{
			standardName="UHDTV Rec709 in Rec2020";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesRec709;
			break;
		}
		case HDTV:
		{
			standardName="HDTV Rec709";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesRec709;
			break;
		}
		case HDTVa:
		{
			standardName="75% HDTV Rec709";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesRec709a;
			break;
		}
		case HDTVb:
		{
			standardName="Color Checker HDTV OPT-Plasma";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesCC6;
			break;
		}
		case sRGB:
		{
			standardName="sRGB";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
            primaries = primariesRec709;
			break;
		}
		default:
		{
            standardName="Unknown";
			whiteColor=illuminantD65;
			whiteName="D65";
			m_white=D65;
		}
	}

    redPrimary = ColorXYZ(primaries[0]);
    greenPrimary = ColorXYZ(primaries[1]);
    bluePrimary = ColorXYZ(primaries[2]);

	if(aWhiteTarget != Default)
		m_white = aWhiteTarget;

	switch(aWhiteTarget)
	{
		case D65:
			standardName+=strModified;
			whiteColor=illuminantD65;
			whiteName="D65";
			break;
		case DCUST:
			standardName+=strModified;
			whiteColor=c_whiteColor;
			whiteName="CUSTOM";
			break;
		case D55:
			standardName+=strModified;
			whiteColor=illuminantD55;
			whiteName="D55";
			break;
		case D50:
			standardName+=strModified;
			whiteColor=illuminantD50;
			whiteName="D50";
			break;
		case D75:
			standardName+=strModified;
			whiteColor=illuminantD75;
			whiteName="D75";
			break;
		case A:
			standardName+=strModified;
			whiteColor=illuminantA;
			whiteName="A";
			break;
		case B:
			standardName+=strModified;
			whiteColor=illuminantB;
			whiteName="B";
			break;
		case C:
			standardName+=strModified;
			whiteColor=illuminantC;
			whiteName="C";
			break;
		case E:
			if(aColorStandard == SDTV)
				break;
			standardName+=strModified;
			whiteColor=illuminantE;
			whiteName="E";
			break;
		case D93:
			standardName+=strModified;
			whiteColor=illuminantD93;
			whiteName="D93";
			break;
		case DCI:
			standardName+=strModified;
			whiteColor=illuminantDCI;
			whiteName="DCI";
			break;
		case Default:
		default:
			break;
	}

    // Compute transformation matrices
	Matrix primariesMatrix(redPrimary);
	primariesMatrix.CMAC(greenPrimary);
	primariesMatrix.CMAC(bluePrimary);	
	
	RGBtoXYZMatrix=ComputeRGBtoXYZMatrix(primariesMatrix, whiteColor);

	XYZtoRGBMatrix=RGBtoXYZMatrix.GetInverse();

	// Adjust reference primary colors Y values relatively to white Y
	ColorxyY aColor(redPrimary);
	aColor[2] = GetRedReferenceLuma (false);
	redPrimary = ColorXYZ(aColor);

	aColor = ColorxyY(greenPrimary);
	aColor[2] = GetGreenReferenceLuma (false);
    greenPrimary = ColorXYZ(aColor);

	aColor = ColorxyY(bluePrimary);
	aColor[2] = GetBlueReferenceLuma (false);
	bluePrimary = ColorXYZ(aColor);

    UpdateSecondary ( yellowSecondary, redPrimary, greenPrimary, bluePrimary );
    UpdateSecondary ( cyanSecondary, greenPrimary, bluePrimary, redPrimary );
    UpdateSecondary ( magentaSecondary, bluePrimary, redPrimary, greenPrimary );
}

CColorReference::~CColorReference()
{
}

CColorReference GetStandardColorReference(ColorStandard aColorStandard)
{
	CColorReference aStandardRef(aColorStandard);
	return aStandardRef;
}

static CColorReference WithWhiteOf(ColorStandard aStandard, const CColorReference& active)
{
	if (active.m_white == DCUST)
		return CColorReference(aStandard, DCUST, -1, " modified", active.GetWhite());
	if (active.m_white != D65 && active.m_white != Default)
		return CColorReference(aStandard, active.m_white);
	return CColorReference(aStandard);
}

CColorReference ContainerInnerReference(const CColorReference& active)
{
	if (active.m_standard == UHDTV3) return WithWhiteOf(UHDTV, active);
	if (active.m_standard == UHDTV4) return WithWhiteOf(HDTV, active);
	return active;
}

CColorReference ContainerTransportReference(const CColorReference& active)
{
	if (active.m_standard == UHDTV3 || active.m_standard == UHDTV4) return WithWhiteOf(UHDTV2, active);
	return active;
}

// The special standards' "primaries" are NOT a gamut: HDTVa carries the 75%
// saturation / 75% amplitude PATCH chromaticities and HDTVb the plasma-optimized
// color-checker ones, both far inside Rec.709. The display being measured is a
// plain Rec.709 one, which is why every consumer that needs an actual colorspace
// substitutes it - GetRGBValue, SetRGBValue, GetDeltaE (via SpecialModeReference),
// GetRefSat's special branch. Use this wherever the substitution is needed on the
// reference as an OBJECT (primaries, matrices) rather than inside those calls.
//
// The white is deliberately NOT carried over, unlike ContainerInner/Transport
// Reference above. SetRGBValue - which is how these modes' references are
// actually manufactured - substitutes a fixed CColorReference(HDTV), i.e.
// Rec.709/D65, whatever white target is active; GetRGBValue and GetDeltaE do the
// same. A basis that tracked the active white would therefore disagree with the
// basis those references were built in for every non-D65 white - reintroducing,
// in a narrower case, the very defect this helper exists to prevent.
// ColorMathTest T10 pins it: 270 assertions fail if this returns
// WithWhiteOf(HDTV, active) instead.
//
// Callers needing the user's WHITE TARGET (grayscale targets, neutral
// classification) must read it from the ACTIVE reference, not from this one.
//
// CC6 is included to match SetRGBValue and GetDeltaE, the two predicates that
// decide what a reference IS. GetRGBValue's omits CC6, so for that (unreachable
// - the enum marks it unused) standard a swatch would decode in the CC6 matrix
// while geometry used Rec.709. Making GetRGBValue consistent would remove the
// wart, but that is a live libHCFR behaviour change on a dead path, so the
// mismatch is left documented rather than fixed here.
CColorReference SpecialModeGamutReference(const CColorReference& active)
{
	if (active.m_standard == HDTVa || active.m_standard == HDTVb || active.m_standard == CC6)
	{
		// Built once, for the reason spelled out above SpecialModeReference():
		// the constructor derives the RGB->XYZ matrix, inverts it and solves four
		// line intersections for the secondaries, and this value never varies.
		// AppendNewProfileMeasures reaches here once per appended patch during a
		// live cube capture - 9261 of them at 21^3.
		//
		// Returned BY VALUE, unlike SpecialModeReference: that one takes no
		// arguments, whereas this returns `active` on the ordinary path, so a
		// reference return would dangle for any caller passing a temporary. The
		// copy is a matrix and a string; the construction it now avoids is a
		// matrix inversion plus four intersections.
		static const CColorReference s_hdtv(HDTV);
		return s_hdtv;
	}
	return active;
}

ColorRGB ContainerPrimaryLinear(const CColorReference& active, int index)
{
	CColorReference inner = ContainerInnerReference(active);
	CColorReference transport = ContainerTransportReference(active);
	ColorXYZ xyz;
	if (index == 0) xyz = inner.GetRed();
	else if (index == 1) xyz = inner.GetGreen();
	else if (index == 2) xyz = inner.GetBlue();
	else if (index == 3) xyz = inner.GetYellow();
	else if (index == 4) xyz = inner.GetCyan();
	else if (index == 5) xyz = inner.GetMagenta();
	else xyz = inner.GetWhite();
	return ColorRGB(xyz, transport);
}

void CColorReference::UpdateSecondary ( ColorXYZ & secondary, const ColorXYZ& primary1, const ColorXYZ& primary2, const ColorXYZ& primaryOpposite )
{
	// Compute intersection between line (primary1-primary2) and line (primaryOpposite-white)
	ColorxyY	prim1(primary1);
	ColorxyY	prim2(primary2);
	ColorxyY	primOppo(primaryOpposite);
	ColorxyY	white(GetWhite());

	double x1 = prim1[0];
	double y1 = prim1[1];
	double x2 = white[0];
	double y2 = white[1];
	double dx1 = prim2[0] - x1;
	double dy1 = prim2[1] - y1;
	double dx2 = primOppo[0] - x2;
	double dy2 = primOppo[1] - y2;
	
	double k = ( ( ( x2 - x1 ) / dx1 ) + ( dx2 / ( dx1 * dy2 ) ) * ( y1 - y2 ) ) / ( 1.0 - ( ( dx2 * dy1 ) / ( dx1 * dy2 ) ) );

	ColorxyY aColor;
	if (CColorReference::m_standard != HDTVb )
	{
    	aColor = ColorxyY ( x1 + k * dx1, y1 + k * dy1, prim1[2] + prim2[2] );
	}
	else //optimized
	{
		if (x1 <= 0.630 && x1 >= 0.610) aColor = ColorxyY(0.418,0.502,0.5644);
		if (x1 <= 0.305 && x1 >= 0.301) aColor = ColorxyY(0.226,0.329,0.4798);
		if (x1 <= 0.247 && x1 >= 0.243) aColor = ColorxyY(0.321,0.157,0.1775);
	}
	secondary = ColorXYZ(aColor);
}

///////////////////////////////////////////////////////////////////
// Sensor references
///////////////////////////////////////////////////////////////////

double defaultSensorToXYZ[3][3] = {	{   7.79025E-05,  5.06389E-05,   6.02556E-05  }, 
									{   3.08665E-05,  0.000131285,   2.94813E-05  },
									{  -9.41924E-07, -4.42599E-05,   0.000271669  } };

//Matrix defaultSensorToXYZMatrix=IdentityMatrix(3);
Matrix defaultSensorToXYZMatrix(&defaultSensorToXYZ[0][0],3,3);
Matrix defaultXYZToSensorMatrix=defaultSensorToXYZMatrix.GetInverse();

CColor noDataColor(FX_NODATA,FX_NODATA,FX_NODATA);

/////////////////////////////////////////////////////////////////////
// ColorRGBDisplay Class
//
//////////////////////////////////////////////////////////////////////

ColorRGBDisplay::ColorRGBDisplay()
{
}

ColorRGBDisplay::ColorRGBDisplay(double aGreyPercent)
{
	// by default use virtual DisplayRGBColor function
    (*this)[0] = aGreyPercent;
    (*this)[1] = aGreyPercent;
    (*this)[2] = aGreyPercent;
}

ColorRGBDisplay::ColorRGBDisplay(double aRedPercent,double aGreenPercent,double aBluePercent)
{
    (*this)[0] = aRedPercent;
    (*this)[1] = aGreenPercent;
    (*this)[2] = aBluePercent;
}

#ifdef LIBHCFR_HAS_WIN32_API

ColorRGBDisplay::ColorRGBDisplay(COLORREF aColor)
{
    (*this)[0] = double(GetRValue(aColor)) / 2.55;
    (*this)[1] = double(GetGValue(aColor)) / 2.55;
    (*this)[2] = double(GetBValue(aColor)) / 2.55;
}

COLORREF ColorRGBDisplay::GetColorRef(bool is16_235) const
{

    BYTE r(ConvertPercentToBYTE((*this)[0], is16_235));
    BYTE g(ConvertPercentToBYTE((*this)[1], is16_235));
    BYTE b(ConvertPercentToBYTE((*this)[2], is16_235));
    return RGB(r, g, b);
}

int ColorRGBDisplay::TestWindowShownCode(int pickerCode, bool is16_235)
{
    if (!is16_235)
        return pickerCode;
    int code = (int)floor(pickerCode / 255.0 * 219.0 + 16.0 + 0.5);
    return code < 16 ? 16 : (code > 235 ? 235 : code);
}

int ColorRGBDisplay::TestWindowPickerCode(double percent, bool is16_235)
{
    if (!is16_235)
        return ConvertPercentToCode(percent, false, 8);
    // the c whose mapping is k: c*219/255 is within 0.43 of k-16, so it rounds back
    int k = ConvertPercentToCode(percent, true, 8);
    int c = (int)floor((k - 16) * 255.0 / 219.0 + 0.5);
    return c < 0 ? 0 : (c > 255 ? 255 : c);
}

BYTE ColorRGBDisplay::ConvertPercentToBYTE(double percent, bool is16_235)
{
    return (BYTE)ConvertPercentToCode(percent, is16_235, 8);
}

// Generalized quantizer: bits=8 is exactly equivalent to the legacy
// ConvertPercentToBYTE behavior (locked by tests/ColorMathTest T1).
// Limited range is 16-235 at 8 bits, 64-940 at 10 bits; clamping is to
// the full 0..maxCode range, matching the legacy convention.
int ColorRGBDisplay::ConvertPercentToCode(double percent, bool is16_235, int bits)
{
    int scale = 1 << (bits - 8);
    int maxCode = (256 << (bits - 8)) - 1;
    double coef;
    double offset;

    if (is16_235)
    {
        coef = (235.0 - 16.0) * scale / 100.0;
        offset = 16.0 * scale;
    }
    else
    {
        coef = (double)maxCode / 100.0;
        offset = 0.0;
    }

    int result((int)floor(offset + percent * coef + 0.5));

    if(result < 0)
    {
        return 0;
    }
    else if(result > maxCode)
    {
        return maxCode;
    }
    else
    {
        return result;
    }
}
#endif // #ifdef LIBHCFR_HAS_WIN32_API

/////////////////////////////////////////////////////////////////////
// implementation of the ColorTriplet class.
//////////////////////////////////////////////////////////////////////
ColorTriplet::ColorTriplet() :
    Matrix(FX_NODATA, 3, 1)
{
}

ColorTriplet::ColorTriplet(const Matrix& matrix) :
    Matrix(matrix)
{
    if(GetRows() != 3 || GetColumns() != 1)
    {
        throw std::logic_error("matrix not right shape to create color");
    }
}

ColorTriplet::ColorTriplet(double a, double b, double c) :
    Matrix(FX_NODATA, 3, 1)
{
    (*this)[0] = a;
    (*this)[1] = b;
    (*this)[2] = c;
}

const double& ColorTriplet::operator[](const int nRow) const
{
    return (*this)(nRow, 0);
}

double& ColorTriplet::operator[](const int nRow)
{
    return (*this)(nRow, 0);
}

bool ColorTriplet::isValid() const
{
    // allow small negative values but reject anything based off FX_NODATA
    return ((*this)[0] > -1.0) && ((*this)[1] > -1.0) && ((*this)[2] > -1.0);
}

/////////////////////////////////////////////////////////////////////
// implementation of the ColorXYZ class.
//////////////////////////////////////////////////////////////////////
ColorXYZ::ColorXYZ()
{
}

ColorXYZ::ColorXYZ(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorXYZ::ColorXYZ(const ColorRGB& RGB, CColorReference colorReference)
{
    if(RGB.isValid())
    {
        CLockWhileInScope dummy(m_matrixSection);
        *this = ColorXYZ(colorReference.RGBtoXYZMatrix*RGB);
    }
}

ColorXYZ::ColorXYZ(const ColorxyY& xyY)
{
    if(xyY.isValid())
    {
        if(xyY[1] != 0)
        {
            (*this)[0] = (xyY[0]*xyY[2])/xyY[1];
            (*this)[1] = xyY[2];
            (*this)[2] = ((1.0 - xyY[0] - xyY[1])*xyY[2])/xyY[1];
        }
    }
}

ColorXYZ::ColorXYZ(double X, double Y, double Z) :
    ColorTriplet(X, Y, Z)
{
}

int ColorXYZ::GetColorTemp(const CColorReference& colorReference) const
{
    double aXYZ[3];
    double aColorTemp;

    aXYZ[0]=(*this)[0];
    aXYZ[1]=(*this)[1];
    aXYZ[2]=(*this)[2];

    if(XYZtoCorColorTemp(aXYZ,&aColorTemp) == 0)
    {
        return (int)aColorTemp;
    }
    else
    {
        ColorRGB rgb(*this, colorReference);
        if(rgb[0] >  rgb[2]) // if red > blue then TC < 1500 else TC > 12000
        {
            return 1499;
        }
        else
        {
            return 12001;
        }
    }

}

// Rec.709/D65 - the space the special standards (HDTVa/HDTVb/CC6) are always
// evaluated in. Built once: a CColorReference constructor derives the RGB->XYZ
// matrix, inverts it and solves four line intersections for the secondaries,
// and this value never varies. Both dE entry points used to build one on EVERY
// call, which dominated their cost (the measures grid alone evaluates them four
// times per cell per refresh, and /accuracytest a few hundred thousand times).
static const CColorReference & SpecialModeReference()
{
	static const CColorReference s_ref(HDTV, D65, 2.2);
	return s_ref;
}

double ColorXYZ::GetDeltaLCH(double YWhite, const ColorXYZ& refColor, double YWhiteRef, const CColorReference & colorReference, int dE_form, bool isGS, int gw_Weight, double &dChrom, double &dHue ) const
{
	// MATH-010: dE_form indexes the switch below, which has no default case, so
	// an out-of-range value (a corrupt ini, or a formula added to the UI but not
	// here) fell through every case and returned an UNINITIALIZED double.
	// Clamped rather than defaulted to 0: a 0 would read as a perfect colour
	// match, which is a worse failure than an obviously wrong number because it
	// is plausible. CIE2000 is the standard general-purpose formula, so an
	// unrecognized index at least yields a defined, comparable value.
	if ( dE_form < 0 || dE_form > DE_FORM_ITP )
		dE_form = 3;
	double dLight = 0.0;
	if (YWhite <= 0) YWhite = 120.;
	if (YWhiteRef <= 0) YWhiteRef = 1.0;
	// dE ITP (form 7) takes the whites from before gray-world weighting.
	const double YWhiteItp = YWhite, YWhiteRefItp = YWhiteRef;
    //gray world weighted white reference

    switch (gw_Weight)
    {
    case 1:
    {
        YWhiteRef = 0.15 * YWhiteRef;
        YWhite = 0.15 * YWhite;
        break;
    }
    case 2:
    {
        YWhiteRef = 0.05 * YWhiteRef;
        YWhite = 0.05 * YWhite;
    }
    }
	const CColorReference & cRef =
		(colorReference.m_standard == HDTVb || colorReference.m_standard == CC6 || colorReference.m_standard == HDTVa)
		? SpecialModeReference() : colorReference;	//special modes assume rec.709
	switch (dE_form)
	{
		case 0:
		{
			//CIE76uv
			ColorLuv LuvRef(refColor, YWhiteRef, cRef);
			ColorLuv Luv(*this, YWhite, cRef);
			dLight = sqrt(pow ((Luv[0] - LuvRef[0]),2));
			dChrom = sqrt(pow((Luv[1] - LuvRef[1]),2));
			dHue = sqrt(pow((Luv[2] - LuvRef[2]),2));
			break;
		}
		case 1:
		{
			//CIE76ab
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			dLight = sqrt(pow ((Lab[0] - LabRef[0]),2));
			dChrom = sqrt(pow((Lab[1] - LabRef[1]),2));
			dHue = sqrt(pow((Lab[2] - LabRef[2]),2));
			break;
		}
		//CIE94
		case 2:
		{
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			double dL2 = pow ((LabRef[0] - Lab[0]),2.0);
			double C1 = sqrt ( pow (LabRef[1],2.0) + pow (LabRef[2],2.0));
			double C2 = sqrt ( pow (Lab[1],2.0) + pow (Lab[2],2.0));
			double dC2 = pow ((C1-C2),2.0);
			double da2 = pow (LabRef[1] - Lab[1],2.0);
			double db2 = pow (LabRef[2] - Lab[2],2.0);
			double dH2 =  (da2 + db2 - dC2);
			//kl=kc=kh=1
//			dE = sqrt ( dL2 + dC2/pow((1+0.045*C1),2.0) + dH2/pow((1+0.015*C1),2.0) );
			dLight = sqrt(dL2);
			dChrom = sqrt(dC2/pow((1+0.045*C1),2.0));
			dHue = sqrt(dH2/pow((1+0.015*C1),2.0));
			break;
		}
		case 3:
		{
			//CIE2000
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			double L1 = LabRef[0];
			double L2 = Lab[0];
			double Lp = (L1 + L2) / 2.0;
			double a1 = LabRef[1];
			double a2 = Lab[1];
			double b1 = LabRef[2];
			double b2 = Lab[2];
			double C1 = sqrt( pow(a1, 2.0) + pow(b1, 2.0) );
			double C2 = sqrt( pow(a2, 2.0) + pow(b2, 2.0) );
			double C = (C1 + C2) / 2.0;
			double G = (1 - sqrt ( pow(C, 7.0) / (pow(C, 7.0) + pow(25, 7.0)) ) ) / 2;
			double a1p = a1 * (1 + G);
			double a2p = a2 * (1 + G);
			double C1p = sqrt ( pow(a1p, 2.0) + pow(b1, 2.0) );
			double C2p = sqrt ( pow(a2p, 2.0) + pow(b2, 2.0) );
			double Cp = (C1p + C2p) / 2.0;
			double h1p = (atan2(b1, a1p) >= 0?atan2(b1, a1p):atan2(b1, a1p) + PI * 2.0);
			double h2p = (atan2(b2, a2p) >= 0?atan2(b2, a2p):atan2(b2, a2p) + PI * 2.0);
			double Hp = ( abs(h1p - h2p) > PI ?(h1p + h2p + PI * 2) / 2.0:(h1p + h2p) / 2.0);
			double T = 1 - 0.17 * cos(Hp - 30. / 180. * PI) + 0.24 * cos(2 * Hp) + 0.32 * cos(3 * Hp + 6.0 / 180. * PI) - 0.20 * cos(4 * Hp - 63.0 / 180. * PI);
			double dhp = ( abs(h2p - h1p) <= PI?(h2p - h1p):((h2p <= h1p)?(h2p - h1p + 2 * PI):(h2p - h1p - 2 * PI)));
			double dLp = L2 - L1;
			double dCp = C2p - C1p;
			double dHp = 2 * sqrt( C1p * C2p ) * sin( dhp / 2);
			double SL = 1 + (0.015 * pow( (Lp - 50), 2.0 ) / sqrt( 20 + pow( Lp - 50, 2.0) ) );
			double SC = 1 + 0.045 * Cp;
			double SH = 1 + 0.015 * Cp * T;
			double dtheta = 30 * exp( -1.0 * pow(( (Hp * 180. / PI - 275.0) / 25.0), 2.0) );
			double RC = 2 * sqrt ( pow(Cp, 7.0) / (pow(Cp, 7.0) + pow(25.0, 7.0)) );
			double RT = -1.0 * RC * sin(2 * dtheta / 180. * PI);
//			dE = sqrt ( pow( dLp / SL, 2.0) + pow( dCp / SC, 2.0) + pow( dHp / SH, 2.0) + RT * (dCp / SC) * (dHp / SH));
			dLight = sqrt(pow( dLp / SL, 2.0));
			dChrom = sqrt(pow( dCp / SC, 2.0));
			dHue = sqrt( pow( dHp / SH, 2.0));
			break;
		}
		case 4:
			//CMC(1:1)
		{
	        ColorLab LabRef(refColor, YWhiteRef, cRef);
		    ColorLab Lab(*this, YWhite, cRef);
			double L1 = LabRef[0];
			double L2 = Lab[0];
			double a1 = LabRef[1];
			double a2 = Lab[1];
			double b1 = LabRef[2];
			double b2 = Lab[2];
			double C1 = sqrt (pow(a1, 2.0) + pow(b1,2.0));
			double C2 = sqrt (pow(a2, 2.0) + pow(b2,2.0));
			double dC = C1 - C2;
			double delL = L1 - L2;
			double da = a1 - a2;
			double db = b1 - b2;
			double dH = sqrt( abs(pow(da, 2.0) + pow(db,2.0) - pow(dC,2.0)) );
			double SL = (L1 < 16?0.511:0.040975*L1/(1+0.01765*L1));
			double SC = 0.0638 * C1/(1 + 0.0131*C1) + 0.638;
			double F = sqrt ( pow(C1,4.0)/(pow(C1,4.0) + 1900) );
			double H1 = atan2(b1,a1) / PI * 180.; 
			H1 = (H1 < 0?H1 + 360:( (H1 >= 360) ? H1-360:H1 ) );
			double T = (H1 <= 345 && H1 >= 164 ? 0.56 + abs(0.2 * cos ((H1 + 168)/180.*PI)) : 0.36 + abs(0.4 * cos((H1+35)/180.*PI)) ); 
			double SH = SC * (F * T + 1 - F);
//			dE = sqrt( pow(delL/SL,2.0)  + pow(dC/SC,2.0) + pow(dH/SH,2.0) );
			dLight = sqrt(pow(delL/SL,2.0));
			dChrom = sqrt(pow(dC/SC,2.0));
			dHue = sqrt( pow(dH/SH,2.0));
			break;
		}
		case 5:
		{
            if (isGS)
            {
    		//CIE76uv
                ColorLuv LuvRef(refColor, YWhiteRef, cRef);
                ColorLuv Luv(*this, YWhite, cRef);
//                dE = sqrt ( pow ((Luv[0] - LuvRef[0]),2) + pow((Luv[1] - LuvRef[1]),2) + pow((Luv[2] - LuvRef[2]),2) );
				dLight = sqrt(pow ((Luv[0] - LuvRef[0]),2));
				dChrom = sqrt(pow((Luv[1] - LuvRef[1]),2));
				dHue = sqrt(pow((Luv[2] - LuvRef[2]),2));
            }
            else
            {
        		//CIE2000
                ColorLab LabRef(refColor, YWhiteRef, cRef);
                ColorLab Lab(*this, YWhite, cRef);
		        double L1 = LabRef[0];
		        double L2 = Lab[0];
		        double Lp = (L1 + L2) / 2.0;
		        double a1 = LabRef[1];
		        double a2 = Lab[1];
		        double b1 = LabRef[2];
		        double b2 = Lab[2];
		        double C1 = sqrt( pow(a1, 2.0) + pow(b1, 2.0) );
		        double C2 = sqrt( pow(a2, 2.0) + pow(b2, 2.0) );
		        double C = (C1 + C2) / 2.0;
		        double G = (1 - sqrt ( pow(C, 7.0) / (pow(C, 7.0) + pow(25, 7.0)) ) ) / 2;
		        double a1p = a1 * (1 + G);
		        double a2p = a2 * (1 + G);
		        double C1p = sqrt ( pow(a1p, 2.0) + pow(b1, 2.0) );
		        double C2p = sqrt ( pow(a2p, 2.0) + pow(b2, 2.0) );
		        double Cp = (C1p + C2p) / 2.0;
		        double h1p = (atan2(b1, a1p) >= 0?atan2(b1, a1p):atan2(b1, a1p) + PI * 2.0);
		        double h2p = (atan2(b2, a2p) >= 0?atan2(b2, a2p):atan2(b2, a2p) + PI * 2.0);
		        double Hp = ( abs(h1p - h2p) > PI ?(h1p + h2p + PI * 2) / 2.0:(h1p + h2p) / 2.0);
		        double T = 1 - 0.17 * cos(Hp - 30. / 180. * PI) + 0.24 * cos(2 * Hp) + 0.32 * cos(3 * Hp + 6.0 / 180. * PI) - 0.20 * cos(4 * Hp - 63.0 / 180. * PI);
		        double dhp = ( abs(h2p - h1p) <= PI?(h2p - h1p):((h2p <= h1p)?(h2p - h1p + 2 * PI):(h2p - h1p - 2 * PI)));
		        double dLp = L2 - L1;
		        double dCp = C2p - C1p;
		        double dHp = 2 * sqrt( C1p * C2p ) * sin( dhp / 2);
		        double SL = 1 + (0.015 * pow( (Lp - 50), 2.0 ) / sqrt( 20 + pow( Lp - 50, 2.0) ) );
		        double SC = 1 + 0.045 * Cp;
		        double SH = 1 + 0.015 * Cp * T;
		        double dtheta = 30 * exp( -1.0 * pow(( (Hp * 180. / PI - 275.0) / 25.0), 2.0) );
		        double RC = 2 * sqrt ( pow(Cp, 7.0) / (pow(Cp, 7.0) + pow(25.0, 7.0)) );
		        double RT = -1.0 * RC * sin(2 * dtheta / 180. * PI);
//		        dE = sqrt ( pow( dLp / SL, 2.0) + pow( dCp / SC, 2.0) + pow( dHp / SH, 2.0) + RT * (dCp / SC) * (dHp / SH));
				dLight = sqrt(pow( dLp / SL, 2.0));
				dChrom = sqrt(pow( dCp / SC, 2.0));
				dHue = sqrt( pow( dHp / SH, 2.0));
            }
		break;
		case 6: //LMS
			{
				//Color needs to be unnormalized and ref normalized
				ColorICtCp LMSRef(refColor, YWhite, cRef);
				ColorICtCp LMS(*this, YWhiteRef, cRef);
				dLight = sqrt(4 * pow ((LMS[0] - LMSRef[0]),2))*240.;
				dChrom = sqrt(0.25 * pow((LMS[1] - LMSRef[1]),2))*240.;
				dHue = sqrt(pow((LMS[2] - LMSRef[2]),2))*240.;
				break;
			}
		case 7: // dE ITP, ITU-R BT.2124 (DeltaEITP.h)
			{
				// Components 720 |dI|, 720 |dT|, 720 |dP| on the same cd/m2 pair
				// GetDeltaE case 7 uses (DeltaEITPNitsFromDEArgs).
				const double m[3] = { (*this)[0], (*this)[1], (*this)[2] };
				const double r[3] = { refColor[0], refColor[1], refColor[2] };
				double mN[3], rN[3], a[3], b[3];
				DeltaEITPNitsFromDEArgs ( m, r, YWhiteItp, YWhiteRefItp, mN, rN );
				XYZNitsToITP ( mN[0], mN[1], mN[2], a[0], a[1], a[2] );
				XYZNitsToITP ( rN[0], rN[1], rN[2], b[0], b[1], b[2] );
				dLight = 720.0 * fabs ( a[0] - b[0] );
				dChrom = 720.0 * fabs ( a[1] - b[1] );
				dHue = 720.0 * fabs ( a[2] - b[2] );
				break;
			}
		}
	}
	return dLight;
}

//////////////////////////////////////////////////////////////////////////
// BT.2390 tone map: one signal in, cd/m2 / 100 out.
//
// getL_EOTF case 10 used to carry two verbatim copies of this block - one for the
// scalar path, one inside the loop that builds the inverse LUT - and the copies had
// already drifted: the knee gate read `E1 <= 1.0` in the scalar copy and `E1 <= 1.2`
// in the builder. Swept over 14.2M points spanning the mastering / target / slider
// grid the two gates agree bit for bit (above E1 = 1 the extrapolated knee always
// exceeds the peak cap, so both clip to the same value), so they are unified here on
// the spec's own domain. One definition also means the forward oracle (ColorMathTest
// T11) and the inverse oracle (T12) exercise the same code, not two lookalikes.
//////////////////////////////////////////////////////////////////////////
static double BT2390ToneMap ( double valx, double m_diffuseL, double m_MinML, double m_MaxML, double m_MinTL, double m_MaxTL, double b_fact, double E2_fact, double E2_fact1 )
{
	double m1=0.1593017578125;
	double m2=78.84375;
	double c1=0.8359375;
	double c2=18.8515625;
	double c3=18.6875;
	// The same value getL_EOTF writes into the file-scope Scale before it dispatches.
	double Scale = m_diffuseL / 94.37844 * 10000.;
	double E1,E2,E3,E4,b,d,KS,T,p,minL,maxL,outL;

	m_MaxML = m_MaxML * m_diffuseL / 94.37844 ;

	if (m_MinML > m_MinTL)
		m_MinML = m_MinTL;

	E1 = valx - pow( (c1 + c2 * pow(m_MinML/Scale,m1)) / (1 + c3 * pow(m_MinML/Scale,m1)), m2);
	d = pow( (c1 + c2 * pow(m_MaxML/Scale,m1)) / (1 + c3 * pow(m_MaxML/Scale,m1)), m2) - pow( (c1 + c2 * pow(m_MinML/Scale,m1)) / (1 + c3 * pow(m_MinML/Scale,m1)), m2);
	E1 = E1 / d;

	// E1 is deliberately left unclamped at BOTH ends here; the single clamp this
	// curve needs is on E2, below. The top end especially must keep falling
	// through: when TargetMaxL > MasterMaxL (a display brighter than the disc,
	// both fields user-editable) maxL > 1, so KS = 1.5*maxL - 0.5 > 1 and the
	// knee never fires. Capping E1 at 1 pins every signal above the mastering
	// peak to PQ(MasterMaxL) - a 1000-nit-mastered disc on a 4000-nit target
	// flat-lines the whole top quarter of the grid at 1000 instead of tracking
	// PQ up to TargetMaxL. The fall-through returns true PQ capped at m_MaxTL,
	// which is what the expansion region wants.

	// d <= 0 is degenerate mastering metadata - a mastering peak at or below the
	// mastering black. E1, minL and maxL are then all +/-inf or NaN, and the floor
	// below would turn a sub-black E2 of -inf into 0 and route a near-zero signal
	// into the tone-map branch, where an infinite b yields a NaN that
	// min(NaN, cap) resolves to the FULL target peak: 1000 cd/m2 for a signal of
	// 1e-7. Leave the floor off for those and the values keep falling through to
	// raw PQ, which is what this returned before the floor existed.
	//
	// The References page cannot produce it: MasterMaxL is validated to
	// [100, 10000] and MasterMinL to [0, 0.5], and over the corners of all four
	// luminance fields - DiffuseL's [1, 200] included - the smallest d is 0.0733.
	// It arrives from a hand-edited INI (ColorHCFRConfig.cpp:566 reads the value
	// back with GetProfileDouble and does not re-validate) or from a direct caller
	// of this public API. d == 0 exactly for MasterMinL = MasterMaxL = 0; d is
	// negative and finite for MasterMinL > MasterMaxL, where every normalised
	// value is a sign-flipped fiction, and the same guard covers it.
	bool bMappable = (d > 0.0);

	minL = (pow( (c1 + c2 * pow(m_MinTL/Scale,m1)) / (1 + c3 * pow(m_MinTL/Scale,m1)), m2)-pow( (c1 + c2 * pow(m_MinML/Scale,m1)) / (1 + c3 * pow(m_MinML/Scale,m1)), m2)) / d;
	maxL = (pow( (c1 + c2 * pow(m_MaxTL/Scale,m1)) / (1 + c3 * pow(m_MaxTL/Scale,m1)), m2)-pow( (c1 + c2 * pow(m_MinML/Scale,m1)) / (1 + c3 * pow(m_MinML/Scale,m1)), m2)) / d;
	KS = 1.5 * maxL - 0.5;
	b = minL;
	E2 = E1;

	double slope = 1.0;
	double lower = KS;
	double upper = pow( (c1 + c2 * pow(m_MaxML/Scale,m1)) / (1 + c3 * pow(m_MaxML/Scale,m1)), m2);
	double mmaxL = lower + E2_fact1 / 100 * (upper - lower);

	// Bounded at 1 because pow((1.0-E1),0.75) is NaN for any E1 above it, and that
	// NaN propagates through slope into E1, where it fails both knee comparisons -
	// the same place E1 > 1 lands on its own. Same 14.2M-point sweep: identical
	// output either way, so this only keeps the NaN out of the arithmetic.
	if (E1 >= mmaxL && E1 <= 1.0 && (upper > lower))
	{
			slope = pow((E1 - mmaxL),2.0) * pow((1.0-E1),0.75)*E2_fact*(2.5*pow(mmaxL,2.0)+3*pow(mmaxL,3.0)) + 1.0;
			E1 = E1 / slope;
	}

	if (E1 >= KS && E1 <= 1.0)
	{
		T = (E1 - KS) / (1.0 - KS);
		E2 = ((2 * pow(T,3.0) - 3 * pow(T,2.0) + 1.0)*KS + (pow(T,3.0) - 2 * pow(T, 2.0) + T) * (1.0 - KS)) + ( -2.0 * pow(T,3.0) + 3.0 * pow(T,2.0)) * maxL;
	}

	// The one clamp. BT.2390's black lift, E3 = E2 + b(1-E2)^p, is defined on
	// E2 in [0,1], and everything that landed outside it used to fall through
	// to the raw, UN-tone-mapped PQ branch below - so near-black got the
	// highlight roll-off but no black lift at all, and Y target at 0% (which
	// returns the display black target directly) could come out ABOVE Y target
	// at 1-5%. Two different inputs reach that dead zone:
	//
	//  - a signal below the mastering display's black, which makes E1 - and
	//    with the knee not firing, E2 - negative;
	//  - a target peak below a third of the mastering range, which drives
	//    KS = 1.5*maxL - 0.5 NEGATIVE, so E1 = 0 clears `E1 >= KS`, enters the
	//    Hermite knee, and the spline hands back a negative E2 (a 30-nit target
	//    off a 10000-nit master read 0.300 cd/m2 at 0% and 0.000040 at 1/1024).
	//
	// Flooring E2 covers both: the lift then runs with E2 = 0 and maps the
	// bottom of the curve onto the black target. An equivalent floor on E1
	// only covers the first, and once this one is here it is measurably inert -
	// 4.51M points over the mastering / target / slider grid, zero rows differ
	// with it removed - so there is one clamp, not two.
	//
	// LOW end only, and a comparison rather than max(). The MSVC max macro
	// answers its second operand for a NaN, and this NaN is load-bearing:
	// TargetMaxL == MasterMaxL puts E1, KS and maxL all at exactly 1 at full
	// signal, so the knee runs with T = 0/0 and E2 comes out NaN. That NaN has
	// to keep failing the gate below and reach raw PQ, which is what returns
	// the display peak at 100%; max(E2, 0.0) floors it to 0 and white reads as
	// black.
	if (bMappable && E2 < 0.0)
		E2 = 0.0;

	if (E2 >= 0.0 && E2 <= 1.0)
	{
		// Pre-existing and deliberately left alone: p < 1 makes the slope of the
		// black lift b(1 - E2)^p diverge as E2 -> 1, so the curve turns over
		// MID-SCALE rather than near black - neither of the two dead-zone
		// mechanisms above, and not something the E2 floor touches. Two entrances,
		// both reachable from the References page: a Black Slope below 0.25
		// (4 * b_fact < 1), or b > 1 from a high target black against a low diffuse
		// white. Bounding p at 1 clears it but moves ~400k of 5.9M rows by up to
		// 6617 cd/m2 - a different change from this one, and listed under "still
		// not monotonic" rather than fixed here.
		p = min(1.0 / b, 4 * b_fact);
		E3 = E2 + b * pow((1.0 - E2),p);
		E3 = (E3 * d + pow( (c1 + c2 * pow(m_MinML/Scale,m1)) / (1 + c3 * pow(m_MinML/Scale,m1)), m2));
		E4 = pow(max(pow(E3,1.0 / m2) - c1,0) / (c2 - c3 * pow(E3, 1.0 / m2)), 1.0 / m1);
		outL = E4 * 10000. / 100.00 * m_diffuseL / 94.37844;
		outL = min(outL, m_MaxTL / 100.0 );
	}
	else
	{
		outL = pow(max(pow(valx,1.0 / m2) - c1,0) / (c2 - c3 * pow(valx, 1.0 / m2)), 1.0 / m1);
		outL = outL * 10000. / 100.00 * m_diffuseL / 94.37844;
		outL = min(outL, m_MaxTL / 100.0);
	}

	return outL;
}

//////////////////////////////////////////////////////////////////////////
// Rebuild BT2390x/y, the 1024-entry sample of the forward curve that case -10
// inverts by nearest-neighbour search. y is in the LUT's own units, nits/10000.
//////////////////////////////////////////////////////////////////////////
static void BuildBT2390Table ( double m_diffuseL, double m_MinML, double m_MaxML, double m_MinTL, double m_MaxTL, double b_fact, double E2_fact, double E2_fact1 )
{
	BT2390x.clear();
	BT2390y.clear();

	for (int i=0; i < 1024; i++)
	{
		double valx = i / 1024.;
		double outL = BT2390ToneMap(valx, m_diffuseL, m_MinML, m_MaxML, m_MinTL, m_MaxTL, b_fact, E2_fact, E2_fact1);
		BT2390x.push_back(valx);
		BT2390y.push_back(outL / 100.0 / m_diffuseL * 94.37844);
	}
}

double getL_EOTF ( double valx, CColor White, CColor Black, double g_rel, double split, int mode, double m_diffuseL, double m_MinML, double m_MaxML, double m_MinTL, double m_MaxTL, bool ToneMap, bool cBT2390, double bbc_gamma, double b_fact, double E2_fact, double E2_fact1, bool bExtendSDR)
{
	// HLG black is its OOTF's lift, bbc_beta / White.Y (case 7 below): the
	// display's target black against its own white, scaled like every other
	// HLG step. Returned here because the OOTF itself would take
	// pow(0, bbc_gamma - 1), inf for a system gamma below 1.
	//
	// The shortcut after it is PQ's: m_MinTL / 100 is PQ's /100 nit scaling,
	// keyed off its tone-mapping switch (the DV curves, 8 and 9, keep the
	// shortcut as they had it; their tables are relative to their own peak, so
	// that value is legacy). It used to
	// catch every mode above 4, so HLG, L* and sRGB took it too - zero with
	// tone mapping off, and with it on (the switch persists after leaving PQ)
	// a black target L* and sRGB do not have and HLG had scaled wrongly. L*
	// and sRGB come out at exactly 0 from their own formulas below.
	// <= 0: a negative signal is clamped to 0 below, which would reach the
	// same pow for HLG, so it takes this return too.
	if (valx <= 0 && mode == 7) return ( White.isValid() && White.GetY() > 0.0 ) ? m_MinTL / White.GetY() : 0.0;
	if (valx == 0 && ( mode == 5 || mode == 8 || mode == 9 )) return (ToneMap?m_MinTL / 100.:0.0);
	if (valx < 0)
		valx = 0;
	if (valx > 1)
	{
		if (mode == 5)
			return 100.;
		// WTW: EXTENDED-range patch sets carry stimulus to ~109.5% (10-bit 1023).
		// Extrapolate the relative SDR curves instead of clipping (see
		// CMeasure::GetRefCC24Sat for the display-model assumption). Bounded 1.1.
		else if (bExtendSDR && (mode == 4 || mode == 6 || mode == 99))
			valx = min(valx, 1.1);
		else
			return 1.;   // HLG(7), DV(8/9), inverse modes: unchanged
	}
	if (ToneMap && mode == 5)
		mode = 10;

	if (ToneMap && mode == -5)
		mode = -10;

//Returns relative output luminance given input luma (stimulus)
//exception is ST2084 which returns an absolute value
//BT1886
	double maxL = White.isValid()?White.GetY():100.0;
	double minL = Black.isValid()?Black.GetY():0.012;
    double yh =  maxL * pow(0.5, g_rel);
    double exp0 = g_rel==0.0?2.4:g_rel;
	double outL, Lbt, offset;
//SMPTE2084
	double m1=0.1593017578125;
    double m2=78.84375;
    double c1=0.8359375;
    double c2=18.8515625;
	double c3=18.6875;
//sRGB
	double outL_sRGB;
    if( valx <= 0.04045 ) {
        outL_sRGB = valx / 12.92;
    }
    else
		outL_sRGB = pow( ( valx + 0.055 ) / 1.055, 2.4 );
//L*
	double outL_lab,t,outL_labF;
	t = 1.0 / 116. * (valx * 100. + 16);
	if ( 29 * t > 6)
		outL_lab = pow(t,3.0);
	else
		outL_lab = 3 * pow((6. / 29.),2) * (t - 4. / 29.);

	t = valx;
	if ( t > pow(6./29.,3))
		outL_labF = pow(t,1.0/3.0);
	else
		outL_labF = t / (3.0 * pow(6./29.,2)) + 4.0 / 29.0;

//BBC hybrid log gamma BT.2100 version

	double outL_bbc, bbc_a = 0.17883277, bbc_b = 1.0 - 4 * bbc_a, bbc_c = 0.5 - bbc_a * log(4 * bbc_a);
	double bbc_alpha = (m_MaxTL - m_MinTL), bbc_beta = m_MinTL;

	offset = split / 100.0 * minL;
    double a = pow ( ( pow (maxL,1.0/exp0 ) - pow ( offset,1.0/exp0 ) ),exp0 );
    double b = ( pow ( offset,1.0/exp0 ) ) / ( pow (maxL,1.0/exp0 ) - pow ( offset,1.0/exp0 ) );

	if (g_rel != 0.)
	{
        exp0 = (log(yh)-log(a))/log(0.5+b);

		//refine
		for (int i = 0;i < 9;i++)
		{
			a = pow ( ( pow (maxL,1.0/exp0 ) - pow ( offset,1.0/exp0 ) ),exp0 );
			b = ( pow ( offset,1.0/exp0 ) ) / ( pow (maxL,1.0/exp0 ) - pow ( offset,1.0/exp0 ) );
			exp0 = (log(yh)-log(a))/log(0.5+b);
		}
	}

	Lbt = ( a * pow ( (valx + b)<0?0:(valx+b), exp0 ) );

	double value;
	Scale = m_diffuseL / 94.37844 * 10000.;

	switch (mode)
	{
		case 4: //BT.1886
			outL = (Lbt + minL * (1 - split / 100.))/(maxL + minL * (1 - split / 100.));
		break;
		case -4: //BT.1886 OETF
			outL = pow((valx*(maxL+minL*(1-split/100.)-minL*(1-split/100.)))/a,1.0/exp0)-b;
//			outL = (Lbt + minL * (1 - split / 100.))/(maxL + minL * (1 - split / 100.));
		break;
		case 5: //BT.2084
			outL = pow(max(pow(valx,1.0 / m2) - c1,0) / (c2 - c3 * pow(valx, 1.0 / m2)), 1.0 / m1);
			outL = outL * 10000. / 100.00 * m_diffuseL / 94.37844; 
			outL = min(outL, m_MaxTL / 100.0);
//			outL = min(outL, 100.0);
		break;
		case -5: //BT.2084 inverse
			outL = pow( (c1 + c2 * pow(valx,m1)) / (1 + c3 * pow(valx,m1)), m2); 
		break;
		case 6: //L*
			outL = outL_lab;
		break;
		case -6: //L* OETF
			outL = (outL_labF * 116.0 - 16.0) / 100.;
		break;
		case 7: //bbc non-linear to linear OOTF[EOTF = OETF^-1]
			if (valx <= 0.5)
				outL_bbc = pow(valx, 2) / 3.0;
			else
				outL_bbc = (exp( (valx - bbc_c)/bbc_a ) + bbc_b) / 12.0;

			outL = (bbc_alpha * pow(outL_bbc, bbc_gamma - 1) * outL_bbc + bbc_beta) / White.GetY();
		break;
		case -7: //bbc linear to non-linear OETF
			if (valx <=  1.0 / 12.0)
				outL_bbc = pow(3 * valx, 0.5);
			else
				outL_bbc = bbc_a * log(12.0 * valx - bbc_b) + bbc_c;

			outL = outL_bbc;
		break;
		case 10: //BT.2084/2390
			if (cBT2390)
			{
				// cBT2390 asks for the inverse LUT to be rebuilt rather than for a
				// value; the table is the product and the return has never been read.
				// case -10 no longer arrives through here - it calls the builder
				// directly - so this is only the public API's way in, and nothing in
				// the tree rebuilds the table this way any more.
				//
				// Which is just as well, because getting here is still gated on the
				// SIGNAL as well as on `ToneMap && mode == 5` promoting to case 10: a
				// caller asking for a rebuild with valx == 0 takes the
				// `valx == 0` PQ early return at the top of this function and
				// builds nothing, leaving BT2390x/y as they were. That is the half of
				// MATH-008 case -10 used to be exposed to; it is why case -10 calls
				// BuildBT2390Table itself rather than coming through here, and it is
				// what any future caller of this branch has to know.
				BuildBT2390Table(m_diffuseL, m_MinML, m_MaxML, m_MinTL, m_MaxTL, b_fact, E2_fact, E2_fact1);
				outL = 0.0;
			}
			else
				outL = BT2390ToneMap(valx, m_diffuseL, m_MinML, m_MaxML, m_MinTL, m_MaxTL, b_fact, E2_fact, E2_fact1);
		break;
		case -10: //BT.2084/2390 inverse curve look-up
			{
				// Build the table, then search it. This used to re-enter getL_EOTF with
				// mode 5 and cBT2390 = TRUE, which made the build depend on getting past
				// the top-of-function guards and on `ToneMap && mode == 5` promoting to
				// case 10. Both let it through without a table: a valx of 0 tripped the
				// `valx == 0` PQ early return and came back before the branch
				// ran (MATH-008), and a caller reaching mode -10 with ToneMap false
				// skipped the promotion entirely - either way the search below indexed
				// BT2390y[0] on an empty vector. Calling the builder directly removes the
				// dependency, along with the 17-argument self-call and the dummy signal
				// it had to pass. The search still runs on the caller's valx.
				BuildBT2390Table(m_diffuseL, m_MinML, m_MaxML, m_MinTL, m_MaxTL, b_fact, E2_fact, E2_fact1);
				value = abs(valx - BT2390y[0]);
				outL = BT2390x[0];
				for (int i = 0; i < (int)BT2390y.size(); i++)
				{
					if (value > abs(valx - BT2390y[i]))
					{
						 value = abs(valx - BT2390y[i]);
						 outL = BT2390x[i];
					}
				}
			}
		break;
		case 99: //sRGB
			outL = outL_sRGB;
		break;
		case 8: //DV_500 Dolby vision 500 cd/m^2 peak
			value = abs(valx - DV_500_EOTF[0].x);
			outL = DV_500_EOTF[0].y;

			for (int i = 0; i < 220; i++)
			{
				if (value > abs(valx - DV_500_EOTF[i].x))
				{
					 value = abs(valx - DV_500_EOTF[i].x);
					 outL = DV_500_EOTF[i].y / DV_500_EOTF[219].y;
				}
			}
		break;
		case -8: //DV_500 Dolby vision
			value = abs(valx - DV_500_EOTF[0].y);
			outL = DV_500_EOTF[0].x;

			for (int i = 0; i < 220; i++)
			{
				if (value > abs(valx - DV_500_EOTF[i].y))
				{
					 value = abs(valx - DV_500_EOTF[i].y);
					 outL = DV_500_EOTF[i].x;
				}
			}
		break;
		case 9: //DV_400 Dolby vision use for 400 cd/m^2 peak
			value = abs(valx - DV_400_EOTF[0].x);
			outL = DV_400_EOTF[0].y;

			for (int i = 0; i < 220; i++)
			{
				if (value > abs(valx - DV_400_EOTF[i].x))
				{
					 value = abs(valx - DV_400_EOTF[i].x);
					 outL = DV_400_EOTF[i].y / DV_400_EOTF[219].y;
				}
			}
		break;
		case -9: //DV_400 Dolby vision
			value = abs(valx - DV_400_EOTF[0].y);
			outL = DV_400_EOTF[0].x;

			for (int i = 0; i < 220; i++)
			{
				if (value > abs(valx - DV_400_EOTF[i].y))
				{
					 value = abs(valx - DV_400_EOTF[i].y);
					 outL = DV_400_EOTF[i].x;
				}
			}
		break;
	}
	return min(max(0,outL),100);
}

double ColorXYZ::GetDeltaE(double YWhite, const ColorXYZ& refColor, double YWhiteRef, const CColorReference & colorReference, int dE_form, bool isGS, int gw_Weight ) const
{
	// MATH-010, as in GetDeltaLCH above: no default case, so an out-of-range
	// dE_form returned an uninitialized double. Clamp to CIE2000.
	if ( dE_form < 0 || dE_form > DE_FORM_ITP )
		dE_form = 3;
	double dE = 0.0;
	if (YWhite <= 0) YWhite = 120.;
	if (YWhiteRef <= 0) YWhiteRef = 1.0;
	// dE ITP (form 7) takes the whites from before gray-world weighting.
	const double YWhiteItp = YWhite, YWhiteRefItp = YWhiteRef;
    //gray world weighted white reference
    switch (gw_Weight)
    {
		case 1:
		{
			YWhiteRef = 0.15 * YWhiteRef;
			YWhite = 0.15 * YWhite;
			break;
		}
		case 2:
		{
			YWhiteRef = 0.05 * YWhiteRef;
			YWhite = 0.05 * YWhite;
		}
    }
	const CColorReference & cRef =
		(colorReference.m_standard == HDTVb || colorReference.m_standard == CC6 || colorReference.m_standard == HDTVa)
		? SpecialModeReference() : colorReference;	//special modes assume rec.709
	switch (dE_form)
	{
		case 0:
		{
			//CIE76uv
			ColorLuv LuvRef(refColor, YWhiteRef, cRef);
			ColorLuv Luv(*this, YWhite, cRef);
			dE = sqrt ( pow ((Luv[0] - LuvRef[0]),2) + pow((Luv[1] - LuvRef[1]),2) + pow((Luv[2] - LuvRef[2]),2) );
			break;
		}
		case 1:
		{
			//CIE76ab
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			dE = sqrt ( pow ((Lab[0] - LabRef[0]),2) + pow((Lab[1] - LabRef[1]),2) + pow((Lab[2] - LabRef[2]),2) );
			break;
		}
		//CIE94
		case 2:
		{
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			double dL2 = pow ((LabRef[0] - Lab[0]),2.0);
			double C1 = sqrt ( pow (LabRef[1],2.0) + pow (LabRef[2],2.0));
			double C2 = sqrt ( pow (Lab[1],2.0) + pow (Lab[2],2.0));
			double dC2 = pow ((C1-C2),2.0);
			double da2 = pow (LabRef[1] - Lab[1],2.0);
			double db2 = pow (LabRef[2] - Lab[2],2.0);
			double dH2 =  (da2 + db2 - dC2);
			//kl=kc=kh=1
			dE = sqrt ( dL2 + dC2/pow((1+0.045*C1),2.0) + dH2/pow((1+0.015*C1),2.0) );
			break;
		}
		case 3:
		{
			//CIE2000
			ColorLab LabRef(refColor, YWhiteRef, cRef);
			ColorLab Lab(*this, YWhite, cRef);
			double L1 = LabRef[0];
			double L2 = Lab[0];
			double Lp = (L1 + L2) / 2.0;
			double a1 = LabRef[1];
			double a2 = Lab[1];
			double b1 = LabRef[2];
			double b2 = Lab[2];
			double C1 = sqrt( pow(a1, 2.0) + pow(b1, 2.0) );
			double C2 = sqrt( pow(a2, 2.0) + pow(b2, 2.0) );
			double C = (C1 + C2) / 2.0;
			double G = (1 - sqrt ( pow(C, 7.0) / (pow(C, 7.0) + pow(25, 7.0)) ) ) / 2;
			double a1p = a1 * (1 + G);
			double a2p = a2 * (1 + G);
			double C1p = sqrt ( pow(a1p, 2.0) + pow(b1, 2.0) );
			double C2p = sqrt ( pow(a2p, 2.0) + pow(b2, 2.0) );
			double Cp = (C1p + C2p) / 2.0;
			double h1p = (atan2(b1, a1p) >= 0?atan2(b1, a1p):atan2(b1, a1p) + PI * 2.0);
			double h2p = (atan2(b2, a2p) >= 0?atan2(b2, a2p):atan2(b2, a2p) + PI * 2.0);
			double Hp = ( abs(h1p - h2p) > PI ?(h1p + h2p + PI * 2) / 2.0:(h1p + h2p) / 2.0);
			double T = 1 - 0.17 * cos(Hp - 30. / 180. * PI) + 0.24 * cos(2 * Hp) + 0.32 * cos(3 * Hp + 6.0 / 180. * PI) - 0.20 * cos(4 * Hp - 63.0 / 180. * PI);
			double dhp = ( abs(h2p - h1p) <= PI?(h2p - h1p):((h2p <= h1p)?(h2p - h1p + 2 * PI):(h2p - h1p - 2 * PI)));
			double dLp = L2 - L1;
			double dCp = C2p - C1p;
			double dHp = 2 * sqrt( C1p * C2p ) * sin( dhp / 2);
			double SL = 1 + (0.015 * pow( (Lp - 50), 2.0 ) / sqrt( 20 + pow( Lp - 50, 2.0) ) );
			double SC = 1 + 0.045 * Cp;
			double SH = 1 + 0.015 * Cp * T;
			double dtheta = 30 * exp( -1.0 * pow(( (Hp * 180. / PI - 275.0) / 25.0), 2.0) );
			double RC = 2 * sqrt ( pow(Cp, 7.0) / (pow(Cp, 7.0) + pow(25.0, 7.0)) );
			double RT = -1.0 * RC * sin(2 * dtheta / 180. * PI);
			dE = sqrt ( pow( dLp / SL, 2.0) + pow( dCp / SC, 2.0) + pow( dHp / SH, 2.0) + RT * (dCp / SC) * (dHp / SH));
			break;
		}
		case 4:
			//CMC(1:1)
		{
	        ColorLab LabRef(refColor, YWhiteRef, cRef);
		    ColorLab Lab(*this, YWhite, cRef);
			double L1 = LabRef[0];
			double L2 = Lab[0];
			double a1 = LabRef[1];
			double a2 = Lab[1];
			double b1 = LabRef[2];
			double b2 = Lab[2];
			double C1 = sqrt (pow(a1, 2.0) + pow(b1,2.0));
			double C2 = sqrt (pow(a2, 2.0) + pow(b2,2.0));
			double dC = C1 - C2;
			double delL = L1 - L2;
			double da = a1 - a2;
			double db = b1 - b2;
			double dH = sqrt( abs(pow(da, 2.0) + pow(db,2.0) - pow(dC,2.0)) );
			double SL = (L1 < 16?0.511:0.040975*L1/(1+0.01765*L1));
			double SC = 0.0638 * C1/(1 + 0.0131*C1) + 0.638;
			double F = sqrt ( pow(C1,4.0)/(pow(C1,4.0) + 1900) );
			double H1 = atan2(b1,a1) / PI * 180.; 
			H1 = (H1 < 0?H1 + 360:( (H1 >= 360) ? H1-360:H1 ) );
			double T = (H1 <= 345 && H1 >= 164 ? 0.56 + abs(0.2 * cos ((H1 + 168)/180.*PI)) : 0.36 + abs(0.4 * cos((H1+35)/180.*PI)) ); 
			double SH = SC * (F * T + 1 - F);
			dE = sqrt( pow(delL/SL,2.0)  + pow(dC/SC,2.0) + pow(dH/SH,2.0) );
			break;
		}
		case 5:
		{
            if (isGS)
            {
    		//CIE76uv
                ColorLuv LuvRef(refColor, YWhiteRef, cRef);
                ColorLuv Luv(*this, YWhite, cRef);
                dE = sqrt ( pow ((Luv[0] - LuvRef[0]),2) + pow((Luv[1] - LuvRef[1]),2) + pow((Luv[2] - LuvRef[2]),2) );
            }
            else
            {
        		//CIE2000
                ColorLab LabRef(refColor, YWhiteRef, cRef);
                ColorLab Lab(*this, YWhite, cRef);
		        double L1 = LabRef[0];
		        double L2 = Lab[0];
		        double Lp = (L1 + L2) / 2.0;
		        double a1 = LabRef[1];
		        double a2 = Lab[1];
		        double b1 = LabRef[2];
		        double b2 = Lab[2];
		        double C1 = sqrt( pow(a1, 2.0) + pow(b1, 2.0) );
		        double C2 = sqrt( pow(a2, 2.0) + pow(b2, 2.0) );
		        double C = (C1 + C2) / 2.0;
		        double G = (1 - sqrt ( pow(C, 7.0) / (pow(C, 7.0) + pow(25, 7.0)) ) ) / 2;
		        double a1p = a1 * (1 + G);
		        double a2p = a2 * (1 + G);
		        double C1p = sqrt ( pow(a1p, 2.0) + pow(b1, 2.0) );
		        double C2p = sqrt ( pow(a2p, 2.0) + pow(b2, 2.0) );
		        double Cp = (C1p + C2p) / 2.0;
		        double h1p = (atan2(b1, a1p) >= 0?atan2(b1, a1p):atan2(b1, a1p) + PI * 2.0);
		        double h2p = (atan2(b2, a2p) >= 0?atan2(b2, a2p):atan2(b2, a2p) + PI * 2.0);
		        double Hp = ( abs(h1p - h2p) > PI ?(h1p + h2p + PI * 2) / 2.0:(h1p + h2p) / 2.0);
		        double T = 1 - 0.17 * cos(Hp - 30. / 180. * PI) + 0.24 * cos(2 * Hp) + 0.32 * cos(3 * Hp + 6.0 / 180. * PI) - 0.20 * cos(4 * Hp - 63.0 / 180. * PI);
		        double dhp = ( abs(h2p - h1p) <= PI?(h2p - h1p):((h2p <= h1p)?(h2p - h1p + 2 * PI):(h2p - h1p - 2 * PI)));
		        double dLp = L2 - L1;
		        double dCp = C2p - C1p;
		        double dHp = 2 * sqrt( C1p * C2p ) * sin( dhp / 2);
		        double SL = 1 + (0.015 * pow( (Lp - 50), 2.0 ) / sqrt( 20 + pow( Lp - 50, 2.0) ) );
		        double SC = 1 + 0.045 * Cp;
		        double SH = 1 + 0.015 * Cp * T;
		        double dtheta = 30 * exp( -1.0 * pow(( (Hp * 180. / PI - 275.0) / 25.0), 2.0) );
		        double RC = 2 * sqrt ( pow(Cp, 7.0) / (pow(Cp, 7.0) + pow(25.0, 7.0)) );
		        double RT = -1.0 * RC * sin(2 * dtheta / 180. * PI);
		        dE = sqrt ( pow( dLp / SL, 2.0) + pow( dCp / SC, 2.0) + pow( dHp / SH, 2.0) + RT * (dCp / SC) * (dHp / SH));
					std::cerr << "Unexpected Exception in measurement thread" << std::endl;
				}
		break;
		}
		case 6:
		{
			//Color needs to be unnormalized and ref normalized
			ColorICtCp ICCRef(refColor, YWhite, cRef);
			ColorICtCp ICC(*this, YWhiteRef, cRef);
			dE = sqrt ( 4 * pow ((ICC[0] - ICCRef[0]),2) + 0.25 * pow((ICC[1] - ICCRef[1]),2) + pow((ICC[2] - ICCRef[2]),2) ) * 240.; //normalization per Pytlarz
			break;
		}
		case 7:
		{
			// dE ITP, ITU-R BT.2124 (DeltaEITP.h). The measurement enters as the
			// meter's cd/m2; the reference as reference * YWhite / YWhiteRef, the
			// target forms 0-5 judge against (DeltaEITPNitsFromDEArgs). isGS, the
			// color standard and gray-world weighting do not apply.
			const double m[3] = { (*this)[0], (*this)[1], (*this)[2] };
			const double r[3] = { refColor[0], refColor[1], refColor[2] };
			double mN[3], rN[3];
			DeltaEITPNitsFromDEArgs ( m, r, YWhiteItp, YWhiteRefItp, mN, rN );
			dE = DeltaEITP ( mN, rN );
			break;
		}
		
	}
	return dE;
}

double ColorXYZ::GetOldDeltaE(const ColorXYZ& refColor) const
{
    ColorxyY xyY(*this);
    ColorxyY xyYRef(refColor);
    double x=xyY[0];
    double y=xyY[1];
    double u = 4.0*x / (-2.0*x + 12.0*y + 3.0); 
    double v = 9.0*y / (-2.0*x + 12.0*y + 3.0); 
    double xRef=xyYRef[0];
    double yRef=xyYRef[1];
    double uRef = 4.0*xRef / (-2.0*xRef + 12.0*yRef + 3.0); 
    double vRef = 9.0*yRef / (-2.0*xRef + 12.0*yRef + 3.0); 

    double dE = 1300.0 * sqrt ( pow((u - uRef),2) + pow((v - vRef),2) );

    return dE;
}

double ColorXYZ::GetDeltaxy(const ColorXYZ& refColor, const CColorReference& colorReference) const
{
	ColorxyY xyY(*this);
    ColorxyY xyYRef(refColor);
    if(!xyYRef.isValid())
    {
        xyYRef = ColorxyY(colorReference.GetWhite());
    }
    double x=xyY[0];
    double y=xyY[1];
    double xRef=xyYRef[0];
    double yRef=xyYRef[1];
    double dxy = sqrt ( pow((x - xRef),2) + pow((y - yRef),2) );
    return dxy;
}

////////////////////////////////////////////////////////////////////
// implementation of the ColorxyY class.
//////////////////////////////////////////////////////////////////////
ColorxyY::ColorxyY()
{
}

ColorxyY::ColorxyY(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorxyY::ColorxyY(const ColorXYZ& XYZ)
{
    if(XYZ.isValid())
    {
        double sum = XYZ[0] + XYZ[1] + XYZ[2];
        if(sum > 0.0)
        {
            (*this)[0] = XYZ[0] / sum;
            (*this)[1] = XYZ[1] / sum;
            (*this)[2] = XYZ[1];
        }
    }
}

ColorxyY::ColorxyY(double x, double y, double YY) :
    ColorTriplet(x, y, YY)
{
}

////////////////////////////////////////////////////////////////////
// implementation of the Colorxyz class.
//////////////////////////////////////////////////////////////////////
Colorxyz::Colorxyz()
{
}

Colorxyz::Colorxyz(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

Colorxyz::Colorxyz(const ColorXYZ& XYZ)
{
    if(XYZ.isValid())
    {
        double sum = XYZ[0] + XYZ[1] + XYZ[2];
        if(sum > 0.0)
        {
            (*this)[0] = XYZ[0] / sum;
            (*this)[1] = XYZ[1] / sum;
            (*this)[2] = XYZ[2] / sum;
        }
    }
}

Colorxyz::Colorxyz(double x, double y, double z) :
    ColorTriplet(x, y, z)
{
}

////////////////////////////////////////////////////////////////////
// implementation of the ColorRGB class.
//////////////////////////////////////////////////////////////////////
ColorRGB::ColorRGB()
{
}

ColorRGB::ColorRGB(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorRGB::ColorRGB(const ColorXYZ& XYZ, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
        CLockWhileInScope dummy(m_matrixSection);
        *this = ColorRGB(colorReference.XYZtoRGBMatrix*XYZ);
    }
}

ColorRGB::ColorRGB(double r, double g, double b) :
    ColorTriplet(r, g, b)
{
}

////////////////////////////////////////////////////////////////////
// implementation of the ColorLab class.
//////////////////////////////////////////////////////////////////////
ColorLab::ColorLab()
{
}

ColorLab::ColorLab(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorLab::ColorLab(const ColorXYZ& XYZ, double YWhiteRef, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
        double scaling = YWhiteRef/colorReference.GetWhite()[1];
        double var_X = XYZ[0]/(colorReference.GetWhite()[0]*scaling);
        double var_Y = XYZ[1]/(colorReference.GetWhite()[1]*scaling);
        double var_Z = XYZ[2]/(colorReference.GetWhite()[2]*scaling);
        const double epsilon(216.0 / 24389.0);
        const double kappa(24389.0 / 27.0);

        if ( var_X > epsilon )
        {
            var_X = pow(var_X,1.0/3.0);
        }
        else
        {
            var_X = (kappa*var_X + 16.0) / 116.0;
        }

        if (var_Y > epsilon)
        {
            var_Y = pow(var_Y,1.0/3.0);
        }
        else
        {
            var_Y = (kappa*var_Y + 16.0) / 116.0;
        }

        if (var_Z > epsilon)
        {
            var_Z = pow(var_Z,1.0/3.0);
        }
        else
        {
            var_Z = (kappa*var_Z + 16.0) / 116.0;
        }

        (*this)[0] = 116.0*var_Y-16.0;	 // CIE-L*
        (*this)[1] = 500.0*(var_X-var_Y); // CIE-a*
        (*this)[2] = 200.0*(var_Y-var_Z); //CIE-b*
    }
}

ColorLab::ColorLab(double l, double a, double b) :
    ColorTriplet(l, a, b)
{
}

//////////////////////////////////////////////////////////////////////
// implementation of the ColorICtCp class.
//////////////////////////////////////////////////////////////////////
ColorICtCp::ColorICtCp()
{
}

ColorICtCp::ColorICtCp(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorICtCp::ColorICtCp(const ColorXYZ& XYZ, double YWhiteRef, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
//		requires physical values cd/m^2
//		ColorRGB XYZRGB=ColorRGB(XYZ, colorReference);
		double scaling = YWhiteRef;
		double var_X = XYZ[0] * scaling ;
		double var_Y = XYZ[1] * scaling ;
		double var_Z = XYZ[2] * scaling ;
		double L,M,S;

		//LMS matrix is normalized to D65 (Von Kries)
		//BT.2020 RGB to LMS includes 4% cross-talk matrix
		if (colorReference.m_standard == UHDTV2 || colorReference.m_standard == UHDTV3 || colorReference.m_standard == UHDTV4)
		{
			L = 0.3592 * var_X + 0.6976 * var_Y - 0.0358 * var_Z;
			M = -0.1922 * var_X + 1.1004 * var_Y + 0.0755 * var_Z;
			S = 0.0070 * var_X + 0.0749 * var_Y + 0.8434 * var_Z;
		}
		else //no cross-talk
		{
			L = 0.4002 * var_X + 0.7076 * var_Y - 0.0808 * var_Z;
			M = -0.2263 * var_X + 1.653 * var_Y + 0.0457 * var_Z;
			S = 0.0 * var_X + 0.0 * var_Y + 0.9182 * var_Z;
		}

		L = min(max(L,0),10000.);
		M = min(max(M,0),10000.);
		S = min(max(S,0),10000.);

		double Lp = getL_EOTF(L / 10000., noDataColor, noDataColor, 0.0, 0.0, -5);
		double Mp = getL_EOTF(M / 10000., noDataColor, noDataColor, 0.0, 0.0, -5);
		double Sp = getL_EOTF(S / 10000., noDataColor, noDataColor, 0.0, 0.0, -5);
		Lp = min(max(Lp,0),1.0);
		Mp = min(max(Mp,0),1.0);
		Sp = min(max(Sp,0),1.0);

        (*this)[0] = (0.5 * Lp + 0.5 * Mp);	 // I
        (*this)[1] = (6610. * Lp - 13613. * Mp + 7003. * Sp) / 4096.; // Ct
        (*this)[2] = (17933. * Lp - 17390. * Mp - 543. * Sp) / 4096.; // Cp
    }
}

ColorICtCp::ColorICtCp(double I, double Ct, double Cp) :
    ColorTriplet(I, Ct, Cp)
{
}

//////////////////////////////////////////////////////////////////////
// implementation of the ColorLMS class.
//////////////////////////////////////////////////////////////////////
ColorLMS::ColorLMS()
{
}

ColorLMS::ColorLMS(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorLMS::ColorLMS(const ColorXYZ& XYZ, double YWhiteRef, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
//		requires physical values cd/m^2
//		ColorRGB XYZRGB=ColorRGB(XYZ, colorReference);
		double scaling = YWhiteRef;
		double var_X = XYZ[0] * scaling ;
		double var_Y = XYZ[1] * scaling ;
		double var_Z = XYZ[2] * scaling ;
		double L,M,S;

		//LMS matrix is normalized to D65 (Von Kries)
		//BT.2020 RGB to LMS includes 4% cross-talk matrix
		if (colorReference.m_standard == UHDTV2 || colorReference.m_standard == UHDTV3 || colorReference.m_standard == UHDTV4)
		{
			L = 0.3592 * var_X + 0.6976 * var_Y - 0.0358 * var_Z;
			M = -0.1922 * var_X + 1.1004 * var_Y + 0.0755 * var_Z;
			S = 0.0070 * var_X + 0.0749 * var_Y + 0.8434 * var_Z;
		}
		else //no cross-talk
		{
			L = 0.4002 * var_X + 0.7076 * var_Y - 0.0808 * var_Z;
			M = -0.2263 * var_X + 1.653 * var_Y + 0.0457 * var_Z;
			S = 0.0 * var_X + 0.0 * var_Y + 0.9182 * var_Z;
		}

		L = min(max(L,0),10000.);
		M = min(max(M,0),10000.);
		S = min(max(S,0),10000.);

        (*this)[0] = L;	 // L
        (*this)[1] = M; // M
        (*this)[2] = S; // S
    }
}

ColorLMS::ColorLMS(double L, double M, double S) :
    ColorTriplet(L, M, S)
{
}

////////////////////////////////////////////////////////////////////
// implementation of the ColorLuv class.
//////////////////////////////////////////////////////////////////////
ColorLuv::ColorLuv()
{
}

ColorLuv::ColorLuv(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorLuv::ColorLuv(const ColorXYZ& XYZ, double YWhiteRef, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
        ColorxyY white(colorReference.GetWhite());
        double scaling = YWhiteRef/white[2];
        const double epsilon(216.0 / 24389.0);
        const double kappa(24389.0 / 27.0);

        double var_Y = XYZ[1]/(white[2]*scaling);

        if(var_Y <= 0.0)
        {
            (*this)[0] = 0.0;
            (*this)[1] = 0.0;
            (*this)[2] = 0.0;
            return;
        }

        if (var_Y > epsilon)
        {
            var_Y = pow(var_Y,1.0/3.0);
        }
        else
        {
            var_Y = (kappa * var_Y + 16.0)/116.0;
        }
        ColorxyY xyY(XYZ);
        double u = 4.0*xyY[0] / (-2.0*xyY[0] + 12.0*xyY[1] + 3.0); 
        double v = 9.0*xyY[1] / (-2.0*xyY[0] + 12.0*xyY[1] + 3.0);
        double u_white = 4.0*white[0] / (-2.0*white[0] + 12.0*white[1] + 3.0); 
        double v_white = 9.0*white[1] / (-2.0*white[0] + 12.0*white[1] + 3.0); 
        (*this)[0] = 116.0*var_Y-16.0;	 // CIE-L*
        (*this)[1] = 13.0 * (*this)[0] * (u - u_white);
        (*this)[2] = 13.0 * (*this)[0] * (v - v_white);
    }
}

ColorLuv::ColorLuv(double l, double a, double b) :
    ColorTriplet(l, a, b)
{
}

////////////////////////////////////////////////////////////////////
// implementation of the ColorLCH class.
//////////////////////////////////////////////////////////////////////
ColorLCH::ColorLCH()
{
}

ColorLCH::ColorLCH(const Matrix& matrix) :
    ColorTriplet(matrix)
{
}

ColorLCH::ColorLCH(const ColorXYZ& XYZ, double YWhiteRef, CColorReference colorReference)
{
    if(XYZ.isValid())
    {
        ColorLab Lab(XYZ, YWhiteRef, colorReference);

        double L = Lab[0];
        double C = sqrt ( (Lab[1]*Lab[1]) + (Lab[2]*Lab[2]) );
        double H = atan2 ( Lab[2], Lab[1] ) / acos(-1.0) * 180.0;

        if ( H < 0.0 )
        {
            H += 360.0;
        }

        (*this)[0] = L;
        (*this)[1] = C;
        (*this)[2] = H;
    }
}

ColorLCH::ColorLCH(double l, double c, double h) :
    ColorTriplet(l, c, h)
{
}

/////////////////////////////////////////////////////////////////////
// ColorMeasure.cpp: implementation of the CColor class.
//
//////////////////////////////////////////////////////////////////////

CColor::CColor():m_XYZValues(1.0,3,1)
{
	m_pSpectrum = NULL;
	m_pLuxValue = NULL;
	m_pRawXYZValues = NULL;
	m_pStimulus = NULL;
	m_pProvenance = NULL;
	m_pTimestamp = NULL;
	m_pWireSetup = NULL;
}

CColor::CColor(const CColor &aColor):m_XYZValues(aColor.m_XYZValues)
{
	m_pSpectrum = NULL;
	m_pLuxValue = NULL;
	m_pRawXYZValues = NULL;
	m_pStimulus = NULL;
	m_pProvenance = NULL;
	m_pTimestamp = NULL;
	m_pWireSetup = NULL;

	if ( aColor.m_pSpectrum )
		m_pSpectrum = new CSpectrum ( *aColor.m_pSpectrum );

	if ( aColor.m_pLuxValue )
		m_pLuxValue = new double ( *aColor.m_pLuxValue );

	if ( aColor.m_pRawXYZValues )
		m_pRawXYZValues = new ColorXYZ ( *aColor.m_pRawXYZValues );

	if ( aColor.m_pStimulus )
		m_pStimulus = new ColorRGBDisplay ( *aColor.m_pStimulus );

	if ( aColor.m_pProvenance )
		m_pProvenance = new CColorProvenance ( *aColor.m_pProvenance );

	if ( aColor.m_pTimestamp )
		m_pTimestamp = new double ( *aColor.m_pTimestamp );

	if ( aColor.m_pWireSetup )
		m_pWireSetup = new CColorWireSetup ( *aColor.m_pWireSetup );
}

CColor::CColor(const ColorXYZ& aMatrix):m_XYZValues(aMatrix)
{
	assert(aMatrix.GetColumns() == 1);
	assert(aMatrix.GetRows() == 3);

	m_pSpectrum = NULL;
	m_pLuxValue = NULL;
	m_pRawXYZValues = NULL;
	m_pStimulus = NULL;
	m_pProvenance = NULL;
	m_pTimestamp = NULL;
	m_pWireSetup = NULL;
}

CColor::CColor(double ax,double ay):m_XYZValues(0.0,3,1)
{
    ColorxyY tempColor(ax,ay,1);
    SetxyYValue(tempColor);

	m_pSpectrum = NULL;
	m_pLuxValue = NULL;
	m_pRawXYZValues = NULL;
	m_pStimulus = NULL;
	m_pProvenance = NULL;
	m_pTimestamp = NULL;
	m_pWireSetup = NULL;
}

CColor::CColor(double aX,double aY, double aZ):m_XYZValues(0.0,3,1)
{
	SetX(aX);
	SetY(aY);
	SetZ(aZ);

	m_pSpectrum = NULL;
	m_pLuxValue = NULL;
	m_pRawXYZValues = NULL;
	m_pStimulus = NULL;
	m_pProvenance = NULL;
	m_pTimestamp = NULL;
	m_pWireSetup = NULL;
}

CColor::CColor(ifstream &theFile):m_XYZValues(0.0,3,1)
{
    uint32_t  version = 0;

    m_pSpectrum = NULL;
    m_pLuxValue = NULL;
    m_pRawXYZValues = NULL;
    m_pStimulus = NULL;
    m_pProvenance = NULL;
    m_pTimestamp = NULL;
    m_pWireSetup = NULL;

    theFile.read((char*)&version, 4);
    version = littleEndianUint32ToHost(version);

    // les données XYZ (on utilise le constructeur de Matrix)
    m_XYZValues = ColorXYZ(Matrix(theFile));

    Matrix XYZtoSensorMatrix = Matrix(theFile);
    Matrix SensorToXYZMatrix = Matrix(theFile);
    if ( version == 2 || version == 4 || version == 5 || version == 6 )
        m_pSpectrum = new CSpectrum (theFile, (version == 2 || version == 4));
    if ( version == 3 || version == 4 || version == 6 )
    {
        double readValue;
        theFile.read((char*)&readValue, 8);
        readValue = littleEndianDoubleToHost(readValue);
        m_pLuxValue = new double(readValue);
    }
}
CColor::~CColor()
{
	ClearSpectrumLux();
}

void CColor::ClearSpectrumLux()
{
	if ( m_pSpectrum )
	{
		delete m_pSpectrum;
		m_pSpectrum = NULL;
	}

	if ( m_pLuxValue )
	{
		delete m_pLuxValue;
		m_pLuxValue = NULL;
	}

	ClearRawXYZValue();
	ClearStimulusValue();
	ClearProvenance();
	ClearTimestamp();
	ClearWireSetup();
}

void CColor::SetRawXYZValue(const ColorXYZ& aRaw)
{
	if ( m_pRawXYZValues )
		delete m_pRawXYZValues;

	m_pRawXYZValues = new ColorXYZ ( aRaw );
}

void CColor::ClearRawXYZValue()
{
	if ( m_pRawXYZValues )
	{
		delete m_pRawXYZValues;
		m_pRawXYZValues = NULL;
	}
}

// Scales the corrected XYZ and, when present, the raw sensor XYZ by the same
// factor. For scalar renormalizations (the set-white-Y rescale, profile-drift
// compensation) this keeps raw provenance exact: a scalar commutes with any
// linear correction - including Bodner's, whose sub-gamut selection depends
// only on the raw chromaticity, which uniform scaling preserves - so a later
// recompute-from-raw reproduces the rescaled value instead of resurrecting
// the pre-rescale reading.
void CColor::ScaleXYZ(double fScale)
{
	SetX(GetX()*fScale);
	SetY(GetY()*fScale);
	SetZ(GetZ()*fScale);
	if ( HasRawXYZValue() )
	{
		ColorXYZ raw = GetRawXYZValue();
		SetRawXYZValue(ColorXYZ(raw[0]*fScale, raw[1]*fScale, raw[2]*fScale));
	}
}

bool CColor::HasRawXYZValue() const
{
	return ( m_pRawXYZValues != NULL );
}

ColorXYZ CColor::GetRawXYZValue() const
{
	return ( m_pRawXYZValues ? (*m_pRawXYZValues) : m_XYZValues );
}

void CColor::SetStimulusValue(const ColorRGBDisplay& aStimulus)
{
	if ( m_pStimulus )
		delete m_pStimulus;

	m_pStimulus = new ColorRGBDisplay ( aStimulus );
}

void CColor::ClearStimulusValue()
{
	if ( m_pStimulus )
	{
		delete m_pStimulus;
		m_pStimulus = NULL;
	}
}

bool CColor::HasStimulusValue() const
{
	return ( m_pStimulus != NULL );
}

ColorRGBDisplay CColor::GetStimulusValue() const
{
	return ( m_pStimulus ? (*m_pStimulus) : ColorRGBDisplay() );
}

void CColor::SetProvenance(const CColorProvenance& aProv)
{
	if ( m_pProvenance )
		delete m_pProvenance;

	m_pProvenance = new CColorProvenance ( aProv );
}

void CColor::ClearProvenance()
{
	if ( m_pProvenance )
	{
		delete m_pProvenance;
		m_pProvenance = NULL;
	}
}

bool CColor::HasProvenance() const
{
	return ( m_pProvenance != NULL );
}

CColorProvenance CColor::GetProvenance() const
{
	return ( m_pProvenance ? (*m_pProvenance) : CColorProvenance() );
}

void CColor::SetTimestamp(double aTimestamp)
{
	if ( m_pTimestamp )
		delete m_pTimestamp;

	m_pTimestamp = new double ( aTimestamp );
}

void CColor::ClearTimestamp()
{
	if ( m_pTimestamp )
	{
		delete m_pTimestamp;
		m_pTimestamp = NULL;
	}
}

bool CColor::HasTimestamp() const
{
	return ( m_pTimestamp != NULL );
}

double CColor::GetTimestamp() const
{
	return ( m_pTimestamp ? (*m_pTimestamp) : 0.0 );
}

void CColor::SetWireSetup(const CColorWireSetup& aWire)
{
	if ( m_pWireSetup )
		delete m_pWireSetup;

	m_pWireSetup = new CColorWireSetup ( aWire );
}

void CColor::ClearWireSetup()
{
	if ( m_pWireSetup )
	{
		delete m_pWireSetup;
		m_pWireSetup = NULL;
	}
}

bool CColor::HasWireSetup() const
{
	return ( m_pWireSetup != NULL );
}

CColorWireSetup CColor::GetWireSetup() const
{
	return ( m_pWireSetup ? (*m_pWireSetup) : CColorWireSetup() );
}

CColor& CColor::operator =(const CColor& aColor)
{
	if(&aColor == this)
		return *this;

	m_XYZValues = aColor.m_XYZValues;

	ClearSpectrumLux();

	if ( aColor.m_pSpectrum )
		m_pSpectrum = new CSpectrum ( *aColor.m_pSpectrum );

	if ( aColor.m_pLuxValue )
		m_pLuxValue = new double ( *aColor.m_pLuxValue );

	if ( aColor.m_pRawXYZValues )
		m_pRawXYZValues = new ColorXYZ ( *aColor.m_pRawXYZValues );

	if ( aColor.m_pStimulus )
		m_pStimulus = new ColorRGBDisplay ( *aColor.m_pStimulus );

	if ( aColor.m_pProvenance )
		m_pProvenance = new CColorProvenance ( *aColor.m_pProvenance );

	if ( aColor.m_pTimestamp )
		m_pTimestamp = new double ( *aColor.m_pTimestamp );

	if ( aColor.m_pWireSetup )
		m_pWireSetup = new CColorWireSetup ( *aColor.m_pWireSetup );

	return *this;
}

const double & CColor::operator[](const int nRow) const
{ 
	assert(nRow < m_XYZValues.GetRows());
	return m_XYZValues[nRow];
}

double & CColor::operator[](const int nRow)
{ 
	assert(nRow < m_XYZValues.GetRows());
	return m_XYZValues[nRow];
}

double CColor::GetLuminance() const
{
	return GetY();
}

double CColor::GetDeltaE(const CColor & refColor) const
{
    return m_XYZValues.GetOldDeltaE(refColor.m_XYZValues);
}

double CColor::GetDeltaE(double YWhite, const CColor & refColor, double YWhiteRef, const CColorReference & colorReference, int dE_form, bool isGS, int gw_Weight ) const
{
		return m_XYZValues.GetDeltaE(YWhite, refColor.m_XYZValues, YWhiteRef, colorReference, dE_form, isGS, gw_Weight );
}

double CColor::GetDeltaLCH(double YWhite, const CColor & refColor, double YWhiteRef, const CColorReference & colorReference, int dE_form, bool isGS, int gw_Weight, double &dC, double &dH ) const
{
		return m_XYZValues.GetDeltaLCH(YWhite, refColor.m_XYZValues, YWhiteRef, colorReference, dE_form, isGS, gw_Weight, dC, dH );
}

double CColor::GetDeltaxy(const CColor & refColor, const CColorReference& colorReference) const
{
    return m_XYZValues.GetDeltaxy(refColor.m_XYZValues, colorReference);
}

ColorXYZ CColor::GetXYZValue() const 
{
	return m_XYZValues;
}

ColorRGB CColor::GetRGBValue(CColorReference colorReference) const 
{
	if(isValid())
	{
		CColorReference aColorRef=CColorReference(HDTV, D65);
        CLockWhileInScope dummy(m_matrixSection);
		return ColorRGB((colorReference.m_standard==HDTVb||colorReference.m_standard==HDTVa)?aColorRef.XYZtoRGBMatrix*(m_XYZValues):colorReference.XYZtoRGBMatrix*(m_XYZValues));
	}
	else
    {
        return ColorRGB();
    }
}

ColorxyY CColor::GetxyYValue() const
{
    return ColorxyY(m_XYZValues);
}

Colorxyz CColor::GetxyzValue() const
{
    return Colorxyz(m_XYZValues);
}

ColorLab CColor::GetLabValue(double YWhiteRef, CColorReference colorReference) const 
{
    return ColorLab(m_XYZValues, YWhiteRef, colorReference);
}

ColorLCH CColor::GetLCHValue(double YWhiteRef, CColorReference colorReference) const 
{
    return ColorLCH(m_XYZValues, YWhiteRef, colorReference);
}

ColorLMS CColor::GetLMSValue(double YWhiteRef, CColorReference colorReference) const 
{
    return ColorLMS(m_XYZValues, YWhiteRef, colorReference);
}

ColorICtCp CColor::GetICtCpValue(double YWhiteRef, CColorReference colorReference) const 
{
    return ColorICtCp(m_XYZValues, YWhiteRef, colorReference);
}

void CColor::SetXYZValue(const ColorXYZ& aColor) 
{
    m_XYZValues = aColor;
}

void CColor::SetRGBValue(const ColorRGB& aColor, CColorReference colorReference) 
{
    if(!aColor.isValid())
    {
		m_XYZValues = ColorXYZ();
        return;
    }
    CLockWhileInScope dummy(m_matrixSection);
	CColorReference aColorRef=CColorReference(HDTV);
	m_XYZValues = ColorXYZ( (colorReference.m_standard==HDTVb||colorReference.m_standard==CC6||colorReference.m_standard==HDTVa)?aColorRef.RGBtoXYZMatrix*aColor:colorReference.RGBtoXYZMatrix*aColor);
}

void CColor::SetxyYValue(double x, double y, double Y) 
{
    ColorxyY xyY(x, y, Y);
    m_XYZValues = ColorXYZ(xyY);
}

void CColor::SetxyYValue(const ColorxyY& xyY)
{
    m_XYZValues = ColorXYZ(xyY);
}

bool CColor::isValid() const
{
    return m_XYZValues.isValid();
}

void CColor::SetSpectrum ( CSpectrum & aSpectrum )
{
	if ( m_pSpectrum )
	{
		delete m_pSpectrum;
		m_pSpectrum = NULL;
	}

	m_pSpectrum = new CSpectrum ( aSpectrum );
}

void CColor::ResetSpectrum ()
{
	if ( m_pSpectrum )
	{
		delete m_pSpectrum;
		m_pSpectrum = NULL;
	}
}

bool CColor::HasSpectrum () const
{
	return ( m_pSpectrum != NULL );
}

CSpectrum CColor::GetSpectrum () const
{
	if ( m_pSpectrum )
		return CSpectrum ( *m_pSpectrum );
	else
		return CSpectrum ( 0, 0, 0, 0 );
}

void CColor::SetLuxValue ( double LuxValue )
{
	if ( m_pLuxValue == NULL )
		m_pLuxValue = new double;

	* m_pLuxValue = LuxValue;
}

void CColor::ResetLuxValue ()
{
	if ( m_pLuxValue )
	{
		delete m_pLuxValue;
		m_pLuxValue = NULL;
	}
}

bool CColor::HasLuxValue () const
{
	return ( m_pLuxValue != NULL );
}

double CColor::GetLuxValue () const
{
	return ( m_pLuxValue ? (*m_pLuxValue) : 0.0 );

}

double CColor::GetLuxOrLumaValue (const int luminanceCurveMode) const
{
	// Return Luxmeter value when option authorize it and luxmeter value exists.
	return ( luminanceCurveMode == 1 && m_pLuxValue ? (*m_pLuxValue) : GetY() );
}

double CColor::GetPreferedLuxValue (bool preferLuxmeter) const
{
	// Return Luxmeter value when option authorize it and luxmeter value exists.
	return ( preferLuxmeter && m_pLuxValue ? (*m_pLuxValue) : GetY() );
}

void CColor::applyAdjustmentMatrix(const Matrix& adjustment)
{
    if(m_XYZValues.isValid())
    {
        ColorXYZ newValue(adjustment * m_XYZValues);
        m_XYZValues = newValue;
    }
}

void CColor::Output(ostream& ostr) const
{
    m_XYZValues.Output(ostr);
}

ostream& operator <<(ostream& ostr, const CColor& obj)
{
    obj.Output(ostr);
    return ostr;
}

#ifdef LIBHCFR_HAS_MFC
bool CColor::s_bStoreLegacy = false;

void CColor::Serialize(CArchive& archive)
{
	// Stream version = base + 100 (issue #193). The base encodes spectrum/lux
	// presence exactly as it always has (1/3/5/6 written; 2 and 4 are real old
	// files with an int bandwidth), and everything optional beyond that lives
	// in a tagged extension trailer (ArchiveExtension.h, tags in ArchiveTags.h)
	// that a reader walks by byte count, so a field this build does not know
	// is skipped, never a desync. Files at version 100+ drop the two dead 3x3
	// "ignore" matrices (184 bytes per color) that every legacy version carried.
	//
	// Versions 10..99 were the unreleased tens-digit bitfield encoding of the
	// Bodner branch (+10 raw, +20 stimulus); they never shipped and are
	// rejected rather than parsed.
	if (archive.IsStoring())
	{
		int base = 1;

		if ( m_pLuxValue )
		{
			if ( m_pSpectrum )
				base = 6;
			else
				base = 3;
		}
		else if ( m_pSpectrum )
		{
			base = 5;
		}

		if ( s_bStoreLegacy )
		{
			// SaveOldCalibrationFile only (CColorLegacyStoreScope): the pre-#193
			// layout, which a 4.1 reader accepts. Bare base 1/3/5/6, XYZ, the two
			// zero 3x3 "ignore" matrices, then spectrum and lux in the order the
			// legacy reader expects, and no trailer. Raw XYZ, stimulus,
			// timestamp, provenance and the wire setup have no legacy
			// encoding and are dropped. T19 (g) pins these bytes against the (c) goldens
			// captured from the old writer.
			archive << base;
			m_XYZValues.Serialize(archive) ;

			Matrix ignore(0.0, 3, 3);
			ignore.Serialize(archive);
			ignore.Serialize(archive);

			if ( m_pSpectrum )
			{
				archive << m_pSpectrum -> GetRows ();
				archive << m_pSpectrum -> m_WaveLengthMin;
				archive << m_pSpectrum -> m_WaveLengthMax;
				archive << m_pSpectrum -> m_BandWidth;
				// CSpectrum v1 (version int, then the matrix): a 4.1 reader
				// refuses the v2 that CSpectrum::Serialize now writes.
				archive << (int) 1;
				m_pSpectrum -> Matrix::Serialize(archive);
			}

			if ( m_pLuxValue )
				archive << (* m_pLuxValue);
			return;
		}

		archive << ( base + 100 );
		m_XYZValues.Serialize(archive) ;

		if ( m_pSpectrum )
		{
			archive << m_pSpectrum -> GetRows ();
			archive << m_pSpectrum -> m_WaveLengthMin;
			archive << m_pSpectrum -> m_WaveLengthMax;
			archive << m_pSpectrum -> m_BandWidth;
			m_pSpectrum -> Serialize(archive);
		}

		if ( m_pLuxValue )
			archive << (* m_pLuxValue);

		// The trailer is written unconditionally: an empty one is four zero
		// bytes, and its presence never depends on the data.
		CExtensionWriter ext;

		if ( m_pRawXYZValues )
		{
			m_pRawXYZValues -> Serialize ( ext.BeginTag ( ArchiveTag::COLOR_RAW_XYZ ) );
			ext.EndTag ();
		}

		if ( m_pStimulus )
		{
			m_pStimulus -> Serialize ( ext.BeginTag ( ArchiveTag::COLOR_STIMULUS ) );
			ext.EndTag ();
		}

		if ( m_pTimestamp )
		{
			ext.BeginTag ( ArchiveTag::COLOR_TIMESTAMP ) << (* m_pTimestamp);
			ext.EndTag ();
		}

		if ( m_pProvenance )
		{
			// patchNumber, sequenceIndex, srcBits, srcRange, name, role. New
			// fields go after role; never reorder (see CColorProvenance).
			CArchive& value = ext.BeginTag ( ArchiveTag::COLOR_PROVENANCE );
			value << m_pProvenance->patchNumber;
			value << m_pProvenance->sequenceIndex;
			value << m_pProvenance->srcBits;
			value << m_pProvenance->srcRange;
			value << CString ( m_pProvenance->name.c_str() );
			value << m_pProvenance->role;
			ext.EndTag ();
		}

		if ( m_pWireSetup )
		{
			// realDrive (as int 1/0), wireBits, encodingRange, deviceRange,
			// generatorId, outputMode, wireCode[0..2]. New fields go at the
			// end; never reorder (ArchiveTags.h, COLOR_WIRE_SETUP).
			CArchive& value = ext.BeginTag ( ArchiveTag::COLOR_WIRE_SETUP );
			value << (int) ( m_pWireSetup->realDrive ? 1 : 0 );
			value << m_pWireSetup->wireBits;
			value << m_pWireSetup->encodingRange;
			value << m_pWireSetup->deviceRange;
			value << m_pWireSetup->generatorId;
			value << m_pWireSetup->outputMode;
			value << m_pWireSetup->wireCode[0];
			value << m_pWireSetup->wireCode[1];
			value << m_pWireSetup->wireCode[2];
			ext.EndTag ();
		}

		ext.Write(archive);
	}
	else
	{
		// Load into a temporary and assign only once the whole block has been
		// read: an exception anywhere in LoadFrom (a newer or unreleased
		// version, a truncated or malformed trailer) propagates before the
		// assignment, so a refused load leaves this color exactly as it was.
		CColor loaded;
		loaded.LoadFrom(archive);
		*this = loaded;
	}
}

void CColor::LoadFrom(CArchive& archive)
{
	int version;
	archive >> version;

	if ( version >= 10 && version < 100 )
		throw new CNewerSchemaException ( "CColor", version, true );
	if ( version >= 200 )
		throw new CNewerSchemaException ( "CColor", version );

	int  base = version % 100;
	bool hasTrailer = ( version >= 100 );

	// 1..6, not the writer's {1,3,5,6}: bases 2 and 4 are genuinely old
	// files that store the spectrum bandwidth as an int.
	if ( base < 1 || base > 6 )
		AfxThrowArchiveException ( CArchiveException::badSchema );

	m_XYZValues.Serialize(archive) ;

	if ( ! hasTrailer )
	{
		// Legacy only: two 3x3 matrices that were never read back.
		Matrix ignore(0.0, 3, 3);
		ignore.Serialize(archive);
		ignore.Serialize(archive);
	}

	if ( m_pSpectrum )
	{
		delete m_pSpectrum;
		m_pSpectrum = NULL;
	}

	if ( m_pLuxValue )
	{
		delete m_pLuxValue;
		m_pLuxValue = NULL;
	}

	if ( m_pRawXYZValues )
	{
		delete m_pRawXYZValues;
		m_pRawXYZValues = NULL;
	}

	if ( m_pStimulus )
	{
		delete m_pStimulus;
		m_pStimulus = NULL;
	}

	if ( m_pTimestamp )
	{
		delete m_pTimestamp;
		m_pTimestamp = NULL;
	}

	if ( m_pProvenance )
	{
		delete m_pProvenance;
		m_pProvenance = NULL;
	}

	if ( m_pWireSetup )
	{
		delete m_pWireSetup;
		m_pWireSetup = NULL;
	}

	if ( base == 2 || base == 4 || base == 5 || base == 6 )
	{
		int NbBands, WaveLengthMin, WaveLengthMax;
		double dBandWidth;
		archive >> NbBands;
		archive >> WaveLengthMin;
		archive >> WaveLengthMax;
		if ( base == 2 || base == 4 )
		{
			int nBandWidth;
			archive >> nBandWidth;
			dBandWidth = nBandWidth;
		}
		else
		{
			archive >> dBandWidth;
		}
		m_pSpectrum = new CSpectrum ( NbBands, WaveLengthMin, WaveLengthMax, dBandWidth );
		m_pSpectrum -> Serialize(archive);
	}

	if ( base == 3 || base == 4 || base == 6 )
	{
		m_pLuxValue = new double;
		archive >> (* m_pLuxValue);
	}

	if ( hasTrailer )
	{
		CExtensionReader ext(archive);
		BYTE  tag;
		DWORD cb;

		while ( ext.Next(tag, cb) )
		{
			switch ( tag )
			{
				// A repeated tag replaces the earlier value (last one wins);
				// the earlier allocation is freed, not leaked. Readers must not
				// rely on a tag appearing at most once.
				case ArchiveTag::COLOR_RAW_XYZ:
				{
					// This runs on Serialize's temporary, so a short or
					// malformed value throws out of here and the caller's
					// color is never assigned - it is left as it was.
					CArchive& value = ext.Value();
					delete m_pRawXYZValues;
					m_pRawXYZValues = NULL;
					m_pRawXYZValues = new ColorXYZ ( Matrix(0.0,3,1) );
					m_pRawXYZValues -> Serialize(value);
					break;
				}

				case ArchiveTag::COLOR_STIMULUS:
				{
					CArchive& value = ext.Value();
					delete m_pStimulus;
					m_pStimulus = NULL;
					m_pStimulus = new ColorRGBDisplay ( 0.0, 0.0, 0.0 );
					m_pStimulus -> Serialize(value);
					break;
				}

				case ArchiveTag::COLOR_TIMESTAMP:
				{
					CArchive& value = ext.Value();
					delete m_pTimestamp;
					m_pTimestamp = NULL;
					m_pTimestamp = new double;
					value >> (* m_pTimestamp);
					break;
				}

				case ArchiveTag::COLOR_PROVENANCE:
				{
					CArchive& value = ext.Value();
					delete m_pProvenance;
					m_pProvenance = NULL;
					m_pProvenance = new CColorProvenance;
					value >> m_pProvenance->patchNumber;
					value >> m_pProvenance->sequenceIndex;
					value >> m_pProvenance->srcBits;
					value >> m_pProvenance->srcRange;
					CString name;
					value >> name;
					m_pProvenance->name = (LPCTSTR) name;
					// The role was appended after the first five fields, so a
					// value may end before it. Flush hands the archive's unread
					// buffer back to the value's memory file, whose position
					// then counts exactly what has been consumed.
					value.Flush();
					CFile* pValueFile = value.GetFile();
					if ( pValueFile->GetLength() - pValueFile->GetPosition() >= sizeof(int) )
						value >> m_pProvenance->role;
					else
						m_pProvenance->role = PROVENANCE_ROLE_UNKNOWN;
					break;
				}

				case ArchiveTag::COLOR_WIRE_SETUP:
				{
					// Append-only: take the whole ints the value holds, in
					// order, and leave every field after them at its default,
					// so a shorter value from an older writer is a partial
					// stamp and never a failed load. Bytes past the ninth int
					// belong to fields this build does not know; Close skips
					// them. realDrive is true only for exactly 1.
					CArchive& value = ext.Value();
					delete m_pWireSetup;
					m_pWireSetup = NULL;
					m_pWireSetup = new CColorWireSetup;
					int v[9];
					DWORD n = cb / (DWORD) sizeof(int);
					if ( n > 9 )
						n = 9;
					for ( DWORD i = 0; i < n; i ++ )
						value >> v[i];
					if ( n > 0 ) m_pWireSetup->realDrive     = ( v[0] == 1 );
					if ( n > 1 ) m_pWireSetup->wireBits      = v[1];
					if ( n > 2 ) m_pWireSetup->encodingRange = v[2];
					if ( n > 3 ) m_pWireSetup->deviceRange   = v[3];
					if ( n > 4 ) m_pWireSetup->generatorId   = v[4];
					if ( n > 5 ) m_pWireSetup->outputMode    = v[5];
					if ( n > 6 ) m_pWireSetup->wireCode[0]   = v[6];
					if ( n > 7 ) m_pWireSetup->wireCode[1]   = v[7];
					if ( n > 8 ) m_pWireSetup->wireCode[2]   = v[8];
					break;
				}

				default:
					ext.Skip();
					break;
			}
		}
		ext.Close();
	}
}
#endif

/////////////////////////////////////////////////////////////////////
// Implementation of the CSpectrum class.

CSpectrum::CSpectrum(int NbBands, int WaveLengthMin, int WaveLengthMax, double BandWidth) : Matrix(0.0,NbBands,1)
{
	m_WaveLengthMin	= WaveLengthMin;
	m_WaveLengthMax = WaveLengthMax;
	m_BandWidth = BandWidth;    
}

CSpectrum::CSpectrum(int NbBands, int WaveLengthMin, int WaveLengthMax, double BandWidth, double * pValues) : Matrix(0.0,NbBands,1)
{
	m_WaveLengthMin	= WaveLengthMin;
	m_WaveLengthMax = WaveLengthMax;
	m_BandWidth = BandWidth;    

	for ( int i = 0; i < NbBands ; i ++ )
		Matrix::operator()(i,0) = pValues [ i ];
}

CSpectrum::CSpectrum (ifstream &theFile, bool oldFileFormat):Matrix()
{
  uint32_t NbBands, WaveLengthMin, WaveLengthMax;
  theFile.read((char*)&NbBands, 4);
  NbBands = littleEndianUint32ToHost(NbBands);
  theFile.read((char*)&WaveLengthMin, 4);
  m_WaveLengthMin = littleEndianUint32ToHost(WaveLengthMin);
  theFile.read((char*)&WaveLengthMax, 4);
  m_WaveLengthMax = littleEndianUint32ToHost(WaveLengthMax);
  if(oldFileFormat)
  {
      uint32_t nBandwidth;
      theFile.read((char*)&nBandwidth, 4);
      m_BandWidth = littleEndianUint32ToHost(nBandwidth);
  }
  else
  {
      double value;
      theFile.read((char*)&value, 8);
      m_BandWidth = littleEndianDoubleToHost(value);
  }
  
  // on saute la version (toujours a 1)
  theFile.seekg(4, ios::cur);
  
  Matrix::readFromFile(theFile);
  
}

const double & CSpectrum::operator[](const int nRow) const
{ 
	assert(nRow < GetRows());
	return Matrix::operator ()(nRow,0); 
}

CColor CSpectrum::GetXYZValue() const
{
	// Not implemented yet
	return noDataColor;
}

#ifdef LIBHCFR_HAS_MFC
void CSpectrum::Serialize(CArchive& archive)
{
	if (archive.IsStoring())
	{
		// v2 (issue #193): v1 plus an extension trailer, empty so far.
		int version=2;
		archive << version;
		Matrix::Serialize(archive);
		CExtensionWriter ext;
		ext.Write(archive);
	}
	else
	{
		int version;
		archive >> version;
		if ( version > 2 )
			throw new CNewerSchemaException ( "CSpectrum", version );
		if ( version < 1 )
			AfxThrowArchiveException ( CArchiveException::badSchema );
		Matrix::Serialize(archive);
		if ( version >= 2 )
		{
			CExtensionReader ext(archive);
			BYTE  tag;
			DWORD cb;
			while ( ext.Next(tag, cb) )
				ext.Skip();
			ext.Close();
		}
	}
}
#endif

// Range a ColourSpace patch-list CSV can declare in its header. Default (no header)
// keeps the historical 8-bit-legal behaviour so pre-existing user files still load.
// Range values are the shared CSV_RANGE_* enum from Color.h (CSV_RANGE_NONE = -1 is the
// no-header legacy default). One spelling for producers and consumers, not two coupled by luck.

// One source code -> HCFR stimulus percentage, honouring the declared bit depth (8 or 10)
// and range. Full: 0..(2^bits-1) -> 0..100. Legal/Extended: black..white (16..235 at 8-bit,
// 64..940 at 10-bit) -> 0..100; Extended keeps super-white (>100%), Legal/legacy clamp [0,100].
double CsvCodeToPercent(double code, int bits, int range)
{
	int maxCode = (1 << bits) - 1;
	if (range == CSV_RANGE_FULL)
		return code * 100.0 / maxCode;
	double black = 16.0  * (1 << (bits - 8));
	double white = 235.0 * (1 << (bits - 8));
	double pct = ( code - black ) / ( white - black ) * 100.0;
	if (range == CSV_RANGE_EXTENDED)
		return pct;
	return ( pct < 0.0 ) ? 0.0 : ( pct > 100.0 ? 100.0 : pct );
}

// Exact inverse of CsvCodeToPercent for percentages that came off the native
// grid (round-to-nearest, clamped to [0, maxCode]); reconstructs definition
// codes from stored stimuli during legacy .chc migration. Extended super-white
// (>100%) maps back onto the legal slope up to the grid ceiling.
bool CsvPatchCodesMatch(const std::vector<CsvPatchRow> & a, const std::vector<CsvPatchRow> & b)
{
	if ( a.size() != b.size() )
		return false;
	for ( size_t i = 0; i < a.size(); i++ )
		if ( a[i].r != b[i].r || a[i].g != b[i].g || a[i].b != b[i].b )
			return false;
	return true;
}

std::string CsvSetNameFromPath(const char * path)
{
	std::string base ( path );
	size_t sl = base.find_last_of ( "\\/" );
	if ( sl != std::string::npos )
		base.erase ( 0, sl + 1 );
	if ( base.size() >= 4 && _stricmp ( base.c_str() + base.size() - 4, ".csv" ) == 0 )
		base.erase ( base.size() - 4 );
	return base;
}

int CsvPercentToCode(double percent, int bits, int range)
{
	int maxCode = (1 << bits) - 1;
	double code;
	if (range == CSV_RANGE_FULL)
		code = percent * maxCode / 100.0;
	else
	{
		double black = 16.0  * (1 << (bits - 8));
		double white = 235.0 * (1 << (bits - 8));
		code = black + percent * ( white - black ) / 100.0;
	}
	int c = (int) floor ( code + 0.5 );
	if ( c < 0 ) c = 0;
	if ( c > maxCode ) c = maxCode;
	return c;
}

bool DrivenCodesFromStimulus ( const double stimPct[3], int bits, int range, int codes[3] )
{
	if ( bits != 8 && bits != 10 )
		return false;
	for ( int k = 0; k < 3; k++ )
		codes[k] = CsvPercentToCode ( stimPct[k], bits, range );
	return true;
}

// Shared low-level patch-list parser: reads a CSV into raw code rows (patch#, R,G,B, name),
// header/patch-column aware, reporting the declared bit depth + range. One parser feeds both
// ReadColorsFromCsv (percentages) and CColorHCFRConfig::GetCColors (codes + names).
int ReadCsvPatchRows(CString csvPath, std::vector<CsvPatchRow> & rows, int maxRows, int * bitsOut, int * rangeOut)
{
	rows.clear();
	if (bitsOut)  *bitsOut  = 8;
	if (rangeOut) *rangeOut = CSV_RANGE_NONE;
	ifstream colorFile(csvPath);
	if (!colorFile)
		return -1;

	std::string line;
	int bits = 8;
	int range = CSV_RANGE_NONE;
	bool hasHeader = false;

	while (std::getline(colorFile, line) && (int)rows.size() < maxRows)
	{
		while (!line.empty() && (line[line.size()-1] == '\r' || line[line.size()-1] == ' ' || line[line.size()-1] == '\t'))
			line.erase(line.size()-1);
		size_t b0 = line.find_first_not_of(" \t");
		if (b0 == std::string::npos)
			continue;

		if (line[b0] == '#')
		{
			// Only a leading '#' line (before any data) that carries a BITDEPTH or RANGE
			// directive declares the format - and that declaration is what marks the file
			// headered (schema = PatchNumber,R,G,B[,Name]). A plain comment must NOT flip a
			// legacy R,G,B[,Name] file's columns, and the range must come from the RANGE
			// token (not a bare "full"/"legal"/"extended" substring that "# full sweep" or
			// "# illegal codes" would trip). Later '#' lines are treated as comments.
			if (rows.empty())
			{
				std::string up = line;
				for (size_t k = 0; k < up.size(); k++) up[k] = (char)toupper((unsigned char)up[k]);
				size_t bp = up.find("BITDEPTH");
				if (bp != std::string::npos)
				{
					int v = atoi(up.c_str() + bp + 8);
					if (v == 8 || v == 10) { bits = v; hasHeader = true; }
				}
				size_t rp = up.find("RANGE");
				if (rp != std::string::npos)
				{
					size_t p = rp + 5;			// first token after "RANGE"
					while (p < up.size() && (up[p] == ' ' || up[p] == '\t' || up[p] == ',' || up[p] == '=' || up[p] == ':')) p++;
					int r = -2;
					if      (up.compare(p, 8, "EXTENDED") == 0) r = CSV_RANGE_EXTENDED;
					else if (up.compare(p, 4, "FULL")     == 0) r = CSV_RANGE_FULL;
					else if (up.compare(p, 5, "LEGAL")    == 0) r = CSV_RANGE_LEGAL;
					if (r != -2) { range = r; hasHeader = true; }
				}
			}
			continue;
		}

		std::string fld[5];
		int nf = 0;
		std::istringstream s(line);
		std::string field;
		while (nf < 5 && std::getline(s, field, ','))
			fld[nf++] = field;
		int base = (hasHeader && nf >= 4) ? 1 : 0;   // skip the leading PatchNumber column when headered
		if (nf < base + 3)
			continue;

		CsvPatchRow pr;
		pr.patch = base ? atoi(fld[0].c_str()) : (int)rows.size();
		pr.r = (int)atof(fld[base].c_str());
		pr.g = (int)atof(fld[base+1].c_str());
		pr.b = (int)atof(fld[base+2].c_str());
		if (nf > base + 3)
		{
			std::string nm = fld[base+3];
			size_t s0 = nm.find_first_not_of(" \t");
			size_t s1 = nm.find_last_not_of(" \t");
			pr.name = (s0 == std::string::npos) ? std::string() : nm.substr(s0, s1 - s0 + 1);
		}
		rows.push_back(pr);
	}
	LabelPatchRows(rows, bits, range);
	if (bitsOut)  *bitsOut  = bits;
	if (rangeOut) *rangeOut = range;
	return (int)rows.size();
}

// Header-aware ColourSpace patch-list importer. An optional first line
// "# BITDEPTH <8|10>, RANGE <FULL|LEGAL|EXTENDED>" (case-insensitive) declares the encoding;
// data rows are "R,G,B" or "PatchNumber,R,G,B[,Name]" - the leading patch-number column is
// read ONLY when a header is present; headerless files (legacy HCFR + plain user CSVs) keep
// R,G,B in fields 0-2 (extra fields e.g. a name/label are ignored). With no header it falls back to the
// historical 8-bit-legal, R,G,B parsing so old files load unchanged. Fills genColors
// sequentially and returns the count (-1 if the file won't open).
// TODO (csv-patchlist): carry PatchNumber/Name/srcBits/srcRange as provenance; thermal sort.
int ReadColorsFromCsv(ColorRGBDisplay* genColors, int maxEntries, CString csvPath)
{
	std::vector<CsvPatchRow> rows;
	int bits, range;
	int n = ReadCsvPatchRows(csvPath, rows, maxEntries, &bits, &range);
	if (n < 0)
		return -1;
	for (int i = 0; i < n; i++)
		genColors[i] = ColorRGBDisplay(
			CsvCodeToPercent(rows[i].r, bits, range),
			CsvCodeToPercent(rows[i].g, bits, range),
			CsvCodeToPercent(rows[i].b, bits, range));
	return n;
}

// Active user patch set override (multi-set picker). The app copies the active
// set's stored definition in here (via SetUserPatchOverride, from GetCColors) so
// the USER case of GenerateCC24Colors below is self-contained - the source CSV
// may have changed or be gone. An owned copy, so no dangling pointers into
// document-owned vectors; installed/cleared exclusively by GetCColors so it
// cannot drift from the target cache.
static std::vector<CsvPatchRow> s_userOverrideRows;
static int s_userOverrideBits = 8;
static int s_userOverrideRange = CSV_RANGE_NONE;
static bool s_userOverrideSet = false;

void SetUserPatchOverride ( const std::vector<CsvPatchRow> & rows, int bits, int range )
{
	s_userOverrideRows = rows;
	s_userOverrideBits = bits;
	s_userOverrideRange = range;
	s_userOverrideSet = true;
}

void ClearUserPatchOverride ()
{
	s_userOverrideRows.clear();
	s_userOverrideBits = 8;
	s_userOverrideRange = CSV_RANGE_NONE;
	s_userOverrideSet = false;
}

static int AppendProfileGray(ColorRGBDisplay* GenColors, int maxEntries, int cnt, int cubeN, double level)
{
	if ( cnt < 0 )
		return -1;
	// skip levels the cube's own gray diagonal already covers
	const double step = 100.0 / (cubeN - 1);
	double k = level / step;
	if ( fabs(k - floor(k + 0.5)) < 1e-6 )
		return cnt;
	if ( GenColors )
	{
		if ( cnt >= maxEntries )
			return -1;
		GenColors[cnt] = ColorRGBDisplay(level, level, level);
	}
	return cnt + 1;
}

// Display profile patch set: full N^3 RGB cube in generation order (r slowest,
// b fastest, each channel at i*100/(N-1) percent), optionally followed by extra
// gray-axis samples: near-black levels below 10%, then a 5% gray ramp from 10%,
// both skipping levels the cube diagonal already covers. The order is
// deterministic so a saved document regenerates the exact list from
// (cubeN, bGrayExtras) alone - changing it breaks saved profiles.
// Pass GenColors == NULL to get the patch count without filling a buffer.
// Returns the patch count, or -1 on a bad cube size / buffer overflow.
int GenerateProfileColors (ColorRGBDisplay* GenColors, int maxEntries, int cubeN, bool bGrayExtras)
{
	if ( cubeN < 2 || cubeN > 21 )
		return -1;

	int cnt = 0;
	const double step = 100.0 / (cubeN - 1);

	for ( int r = 0; r < cubeN; r++ )
	{
		for ( int g = 0; g < cubeN; g++ )
		{
			for ( int b = 0; b < cubeN; b++ )
			{
				if ( GenColors )
				{
					if ( cnt >= maxEntries )
						return -1;
					GenColors[cnt] = ColorRGBDisplay(r * step, g * step, b * step);
				}
				cnt++;
			}
		}
	}

	if ( bGrayExtras )
	{
		static const double nearBlack[] = { 0.5, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0 };
		for ( int i = 0; i < (int)(sizeof(nearBlack)/sizeof(nearBlack[0])); i++ )
			cnt = AppendProfileGray(GenColors, maxEntries, cnt, cubeN, nearBlack[i]);
		for ( int lvl = 10; lvl <= 95; lvl += 5 )
			cnt = AppendProfileGray(GenColors, maxEntries, cnt, cubeN, (double)lvl);
	}

	return cnt;
}

// Remap a display-profile patch list (percent RGB) from inner content space (e.g.
// P3) to the transport (BT.2020) wire encoding, for the UHDTV3/UHDTV4 pseudo-
// spaces. This is the SAME signal round trip GenerateCC24Colors applies to its
// patches: decode with the active EOTF (2.22 SDR / pure PQ / HLG inverse OETF),
// remap inner->transport, re-encode and snap to the native per-range grid.
// GenerateProfileColors is container-agnostic (so a .chc regenerates the same
// cube on any config), so the remap is applied here at capture time. Without it
// the display renders 2020-gamut colors while the references are inner content
// colors -- the measured cloud plots stretched out to the 2020 gamut. No-op for
// non-container standards (inner == transport). mode = m_GammaOffsetType.
void RemapProfileToTransport(ColorRGBDisplay* GenColors, int n, const CColorReference& colorReference, int mode, bool b10bit, bool is16_235)
{
	if ( ! ( colorReference.m_standard == UHDTV3 || colorReference.m_standard == UHDTV4 ) )
		return;
	CColor tempColor;
	bool isPQ = ( mode == 5 ), isHLG = ( mode == 7 );
	for ( int i = 0; i < n; i++ )
	{
		ColorRGB rgb;
		for ( int ch = 0; ch < 3; ch++ )
		{
			double v = ( GenColors[i][ch] <= 0.0 ) ? 0.0 : ( ( GenColors[i][ch] >= 100.0 ) ? 1.0 : GenColors[i][ch] / 100. );
			if ( isPQ )
				rgb[ch] = ( v <= 0.0 ) ? 0.0 : getL_EOTF( v, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0 ) / 100.;
			else if ( isHLG )
				rgb[ch] = HLG_SignalToScene( v );
			else
				rgb[ch] = ( v <= 0.0 || v >= 1.0 ) ? v : pow( v, 2.22 );
		}
		tempColor.SetRGBValue( rgb, ContainerInnerReference( colorReference ) );
		ColorRGB aRGBColor = tempColor.GetRGBValue( ContainerTransportReference( colorReference ) );
		for ( int ch = 0; ch < 3; ch++ )
		{
			double q;
			if ( isPQ )
			{
				double lin = max( aRGBColor[ch], 0.0 );
				q = ( lin <= 0.0 ) ? 0.0 : getL_EOTF( lin, noDataColor, noDataColor, 0.0, 0.0, -5 );
				q = min( max( q, 0.0 ), 1.0 );
			}
			else if ( isHLG )
			{
				double lin = min( max( aRGBColor[ch], 0.0 ), 1.0 );
				q = ( lin <= 0.0 ) ? 0.0 : getL_EOTF( lin, noDataColor, noDataColor, 0.0, 0.0, -7 );
				q = min( max( q, 0.0 ), 1.0 );
			}
			else
			{
				q = min( max( aRGBColor[ch], 0.0 ), 1.0 );
				q = ( q <= 0.0 || q >= 1.0 ) ? q : pow( q, 1.0 / 2.22 );
			}
			GenColors[i][ch] = SnapToVideoGrid( q, b10bit, is16_235 ) * 100.;
		}
	}
}

// Resolve a file-backed CC set (predefined CSV or USER) to its patch-list path and HDR-recalc
// flag. Returns false for inline-array modes (GCD/MCD/CMC/...) that carry no file. Predefined sets
// live in %APPDATA%\color; USER lives in the module directory (usercolors.csv). Single source of
// truth shared by GenerateCC24Colors (drive/reference) and CColorHCFRConfig::GetCColors (grid
// targets + names) so the two can never disagree on which file a CC mode maps to.
bool ResolveCCSetPath(int aCCMode, CString & outPath, bool * recalcOut)
{
	static const struct { int mode; const char * file; bool recalc; } kCsvSets[] =
	{
		{ CM10SAT,       "\\CM 10-Point Saturation (100AMP).csv", true },
		{ CM10SAT75,     "\\CM 10-Point Saturation (75AMP).csv", true },
		{ CM4SAT,        "\\CM 4-Point Saturation (100AMP).csv", true },
		{ CM4SAT75,      "\\CM 4-Point Saturation (75AMP).csv", true },
		{ CM5SAT,        "\\CM 5-Point Saturation (100AMP).csv", true },
		{ CM5SAT75,      "\\CM 5-Point Saturation (75AMP).csv", true },
		{ CM4LUM,        "\\CM 4-Point Luminance.csv", false },
		{ CM5LUM,        "\\CM 5-Point Luminance.csv", false },
		{ CM10LUM,       "\\CM 10-Point Luminance.csv", false },
		{ CM6NB,         "\\CM 6-Point Near Black.csv", false },
		{ CMDNR,         "\\CM Dynamic Range (Clipping).csv", false },
		{ MASCIOR50,     "\\Mascior50_50_BT2020_HDR.csv", false },
		{ RANDOM250,     "\\Random_250.csv", false },
		{ RANDOM500,     "\\Random_500.csv", false },
		{ LG54016,       "\\LG_540_Base_Tone_Curve_2016.csv", false },
		{ LG54017,       "\\LG_540_Base_Tone_Curve_2017.csv", false },
		{ LG100017,      "\\LG_1000_Base_Tone_Curve_2017.csv", false },
		{ LG400017,      "\\LG_4000_Base_Tone_Curve_2017.csv", false },
		{ LGUK65XX,      "\\LG_UK65xx_HDR10_20_Point_Luminance.csv", false },
		{ LGOLEDV12018,  "\\LG_2018_V1_HDR10_20_Point_Luminance.csv", false },
		{ LGOLEDV22018,  "\\LG_2018_V2_HDR10_20_Point_Luminance.csv", false },
		{ LGOLEDV32018,  "\\LG_2018_V3_HDR10_20_Point_Luminance.csv", false },
		{ LGOLED102019,  "\\LG_2019_HDR10_10_Point_Luminance.csv", false },
		{ LGOLED222019,  "\\LG_2019_HDR10_22_Point_Luminance.csv", false },
		{ LGOLED102020,  "\\LG_2020_HDR10_10_Point_Luminance.csv", false },
		{ LGOLED222020,  "\\LG_2020_HDR10_22_Point_Luminance.csv", false },
		{ LGOLED102021,  "\\LG_2021_HDR10_10_Point_Luminance.csv", false },
		{ LGOLED222021,  "\\LG_2021_HDR10_22_Point_Luminance.csv", false },
		{ 0, 0, false }
	};
	if (recalcOut) *recalcOut = false;

	if (aCCMode == USER)
	{
		char modPath[MAX_PATH];
		GetModuleFileName(NULL, modPath, sizeof(modPath));
		char * sl = strrchr(modPath, '\\');
		if (sl) sl[1] = '\0';
		outPath = CString(modPath) + "usercolors.csv";
		return true;   // USER: module-dir usercolors.csv, recalc stays false
	}

	for (int i = 0; kCsvSets[i].file; i++)
		if (kCsvSets[i].mode == aCCMode)
		{
			char * envp = getenv("APPDATA");
			CString appPath = CString(envp ? envp : "") + "\\color";
			if (recalcOut) *recalcOut = kCsvSets[i].recalc;
			outPath = appPath + kCsvSets[i].file;
			return true;
		}
	return false;   // inline-array modes carry no CSV file
}

bool GenerateCC24Colors (const CColorReference& colorReference, ColorRGBDisplay* GenColors, int aCCMode, int mode, bool b10bit, bool is16_235)
{
	//six cases, one for GCD sequence, one for Mascior's disk (Chromapure based), and four different generator only cases
	//GCD
	//MCD
    //CCGS 96 CalMAN ColorChecker SG patterns
    //USER user defined
	bool bOk = true, constant_XYZ = FALSE, m_bRecalc = FALSE;
	int n_elements=24;
	switch (aCCMode)
	{
	case GCD:
		{
//GCD
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
			GenColors [ 0 ] = ColorRGBDisplay( 0, 0, 0 );
            GenColors [ 1 ] = ColorRGBDisplay( 62.1, 62.1, 62.1 );
            GenColors [ 2 ] = ColorRGBDisplay( 73.06, 73.06, 73.06 );
            GenColors [ 3 ] = ColorRGBDisplay( 82.19, 82.19, 82.19 );
            GenColors [ 4 ] = ColorRGBDisplay( 89.95, 89.95, 89.95 );
            GenColors [ 5 ] = ColorRGBDisplay( 100, 100, 100 );
            GenColors [ 6 ] = ColorRGBDisplay( 45.2, 31.96, 26.03 );
            GenColors [ 7 ] = ColorRGBDisplay( 75.8, 58.9, 51.14 );
            GenColors [ 8 ] = ColorRGBDisplay( 36.99, 47.95, 61.19 );
            GenColors [ 9 ] = ColorRGBDisplay( 35.16,42.01,26.03);
            GenColors [ 10 ] = ColorRGBDisplay( 51.14,50.23,68.95);
            GenColors [ 11 ] = ColorRGBDisplay( 38.81,73.97,66.21 );
            GenColors [ 12 ] = ColorRGBDisplay( 84.93,47.03,15.98);
            GenColors [ 13 ] = ColorRGBDisplay( 29.22,36.07,63.93);
            GenColors [ 14 ] = ColorRGBDisplay( 75.80, 32.88,37.90 );
            GenColors [ 15 ] = ColorRGBDisplay( 36.07, 24.20, 42.01);
            GenColors [ 16 ] = ColorRGBDisplay( 62.10, 73.06, 25.11 );
            GenColors [ 17 ] = ColorRGBDisplay( 89.95, 63.01, 17.81 );
            GenColors [ 18 ] = ColorRGBDisplay( 20.09, 24.20, 58.90);
            GenColors [ 19 ] = ColorRGBDisplay( 27.85, 57.99, 27.85);
            GenColors [ 20 ] = ColorRGBDisplay( 68.95, 19.18, 22.83);
            GenColors [ 21 ] = ColorRGBDisplay( 93.15, 78.08, 12.79 );
            GenColors [ 22 ] = ColorRGBDisplay( 73.06, 32.88, 57.08);
            GenColors [ 23 ] = ColorRGBDisplay( 0, 52.05, 63.93);
        break;
		}
	case MCD:
		{
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
	 	    GenColors [ 23 ] = ColorRGBDisplay( 21, 20.5, 21 );
            GenColors [ 22 ] = ColorRGBDisplay( 32.88, 32.88, 32.88 );
            GenColors [ 21 ] = ColorRGBDisplay( 47.49, 47.49, 47.03 );
            GenColors [ 20 ] = ColorRGBDisplay( 62.56, 62.56, 62.56 );
            GenColors [ 19 ] = ColorRGBDisplay( 78.54, 78.54, 78.08 );
            GenColors [ 18 ] = ColorRGBDisplay( 94.98, 94.52, 92.69 );
            GenColors [ 0 ] = ColorRGBDisplay( 44.74, 31.51, 26.03 );
            GenColors [ 1 ] = ColorRGBDisplay( 75.80, 58.45, 50.68 );
            GenColors [ 2 ] = ColorRGBDisplay( 36.99, 47.95, 60.73 );
            GenColors [ 3 ] = ColorRGBDisplay( 34.70,42.47,26.48);
            GenColors [ 4 ] = ColorRGBDisplay( 50.68,50.22,68.49);
            GenColors [ 5 ] = ColorRGBDisplay( 39.27,73.97,66.21 );
            GenColors [ 6 ] = ColorRGBDisplay( 84.47,47.49,16.44);
            GenColors [ 7 ] = ColorRGBDisplay( 28.77,35.62,64.38);
            GenColors [ 8 ] = ColorRGBDisplay( 75.80, 33.33,38.36 );
            GenColors [ 9 ] = ColorRGBDisplay( 36.07, 24.20, 42.01);
            GenColors [ 10 ] = ColorRGBDisplay( 62.10, 73.06, 24.66 );
            GenColors [ 11 ] = ColorRGBDisplay( 89.95, 63.47, 18.26 );
            GenColors [ 12 ] = ColorRGBDisplay( 19.63, 24.20, 59.36);
            GenColors [ 13 ] = ColorRGBDisplay( 28.31, 57.99, 27.85);
            GenColors [ 14 ] = ColorRGBDisplay( 68.95, 19.18, 22.83);
            GenColors [ 15 ] = ColorRGBDisplay( 93.15, 78.08, 12.79 );
            GenColors [ 16 ] = ColorRGBDisplay( 72.61, 32.42, 57.53);
            GenColors [ 17 ] = ColorRGBDisplay( 11.87, 51.60, 59.82);
		break;
		}
	case CMC:
		{
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
            GenColors [ 0 ] = ColorRGBDisplay( 100,	100,	100);
            GenColors [ 1 ] = ColorRGBDisplay( 89.9543379,	89.9543379,	89.9543379);
            GenColors [ 2 ] = ColorRGBDisplay( 82.19178082,	82.19178082,	82.19178082);
            GenColors [ 3 ] = ColorRGBDisplay( 73.05936073,	73.05936073,	73.05936073);
            GenColors [ 4 ] = ColorRGBDisplay( 62.10045662,	62.10045662,	62.10045662);
            GenColors [ 5 ] = ColorRGBDisplay( 0,	0,	0);
            GenColors [ 6 ] = ColorRGBDisplay( 45.20547945,	31.96347032,	26.02739726);
            GenColors [ 7 ] = ColorRGBDisplay( 75.79908676,	58.90410959,	51.14155251);
            GenColors [ 8 ] = ColorRGBDisplay( 36.98630137,	47.94520548,	61.18721461);
            GenColors [ 9 ] = ColorRGBDisplay( 35.15981735,	42.00913242,	26.02739726);
            GenColors [ 10 ] = ColorRGBDisplay( 51.14155251,	50.2283105,	68.94977169);
            GenColors [ 11 ] = ColorRGBDisplay( 38.81278539,	73.97260274,	66.21004566);
            GenColors [ 12 ] = ColorRGBDisplay( 84.93150685,	47.03196347,	15.98173516);
            GenColors [ 13 ] = ColorRGBDisplay( 29.22374429,	36.07305936,	63.92694064);
            GenColors [ 14 ] = ColorRGBDisplay( 75.79908676,	32.87671233,	37.89954338);
            GenColors [ 15 ] = ColorRGBDisplay( 36.07305936,	24.20091324,	42.00913242);
            GenColors [ 16 ] = ColorRGBDisplay( 62.10045662,	73.05936073,	25.11415525);
            GenColors [ 17 ] = ColorRGBDisplay( 89.9543379,	63.01369863,	17.80821918);
            GenColors [ 18 ] = ColorRGBDisplay( 20.0913242,	24.20091324,	58.90410959);
            GenColors [ 19 ] = ColorRGBDisplay( 27.85388128,	57.99086758,	27.85388128);
            GenColors [ 20 ] = ColorRGBDisplay( 68.94977169,	19.17808219,	22.83105023);
            GenColors [ 21 ] = ColorRGBDisplay( 93.15068493,	78.08219178,	12.78538813);
            GenColors [ 22 ] = ColorRGBDisplay( 73.05936073,	32.87671233,	57.07762557);
            GenColors [ 23 ] = ColorRGBDisplay( 0,	52.05479452,	63.92694064);		
        break;
		}
		//CalMan classic
	case CMS:
		{
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
            GenColors [ 0 ] = ColorRGBDisplay( 100, 100, 100 );
            GenColors [ 1 ] = ColorRGBDisplay( 0, 0, 0 );
            GenColors [ 2 ] = ColorRGBDisplay( 43.83561644,	25.11415525,	15.06849315 );
            GenColors [ 3 ] = ColorRGBDisplay( 79.9086758,	53.88127854,	40.1826484);
            GenColors [ 4 ] = ColorRGBDisplay( 100,	78.08219178,	59.8173516);
            GenColors [ 5 ] = ColorRGBDisplay( 100,	78.08219178,	67.12328767);
            GenColors [ 6 ] = ColorRGBDisplay( 96.80365297,	67.12328767,	48.85844749);
            GenColors [ 7 ] = ColorRGBDisplay( 78.08219178,	54.79452055,	36.07305936);
            GenColors [ 8 ] = ColorRGBDisplay( 56.16438356,	36.07305936,	20.0913242);
			GenColors [ 9 ] = ColorRGBDisplay( 80.82191781,	58.90410959,	45.20547945);
            GenColors [ 10 ] = ColorRGBDisplay( 63.01369863,	33.78995434,	12.78538813);
            GenColors [ 11 ] = ColorRGBDisplay( 84.01826484,	52.05479452,	36.07305936);
            GenColors [ 12 ] = ColorRGBDisplay( 82.19178082,	53.88127854,	41.09589041);
            GenColors [ 13 ] = ColorRGBDisplay( 98.17351598,	59.8173516,	45.20547945);
            GenColors [ 14 ] = ColorRGBDisplay( 78.08219178,	56.16438356,	42.00913242);
            GenColors [ 15 ] = ColorRGBDisplay( 78.99543379,	54.79452055,	42.00913242);
            GenColors [ 16 ] = ColorRGBDisplay( 79.9086758,	56.16438356,	41.09589041);
            GenColors [ 17 ] = ColorRGBDisplay( 47.94520548,	29.22374429,	15.06849315);
            GenColors [ 18 ] = ColorRGBDisplay( 84.93150685,	54.79452055,	36.98630137);
			n_elements= 19;
        break;
		}
		//CalMAN skin
	case CPS:
		{
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
            GenColors [ 0 ] = ColorRGBDisplay( 100, 100, 100 );
            GenColors [ 1 ] = ColorRGBDisplay( 84.47488584,	49.31506849,	34.24657534);
            GenColors [ 2 ] = ColorRGBDisplay( 78.99543379,	55.25114155,	48.40182648);
            GenColors [ 3 ] = ColorRGBDisplay( 93.60730594,	67.57990868,	57.99086758);
            GenColors [ 4 ] = ColorRGBDisplay( 94.52054795,	61.18721461,	52.96803653);
            GenColors [ 5 ] = ColorRGBDisplay( 75.34246575,	56.16438356,	42.92237443);
            GenColors [ 6 ] = ColorRGBDisplay( 74.88584475,	57.07762557,	49.31506849);
            GenColors [ 7 ] = ColorRGBDisplay( 55.25114155,	36.52968037,	24.65753425);
            GenColors [ 8 ] = ColorRGBDisplay( 76.25570776,	56.62100457,	49.7716895);
			GenColors [ 9 ] = ColorRGBDisplay( 75.79908676,	58.90410959,	51.14155251);
            GenColors [ 10 ] = ColorRGBDisplay( 77.16894977,	56.62100457,	48.85844749);
            GenColors [ 11 ] = ColorRGBDisplay( 62.10045662,	34.24657534,	17.80821918);
            GenColors [ 12 ] = ColorRGBDisplay( 47.03196347,	29.6803653,	18.72146119);
            GenColors [ 13 ] = ColorRGBDisplay( 81.73515982,	52.96803653,	42.46575342);
            GenColors [ 14 ] = ColorRGBDisplay( 82.64840183,	56.16438356,	43.83561644);
            GenColors [ 15 ] = ColorRGBDisplay( 93.15068493,	68.49315068,	48.40182648);
            GenColors [ 16 ] = ColorRGBDisplay( 81.73515982,	60.2739726,	42.46575342);
            GenColors [ 17 ] = ColorRGBDisplay( 45.20547945,	31.96347032,	26.48401826);
            GenColors [ 18 ] = ColorRGBDisplay( 76.25570776,	58.90410959,	51.14155251);
			n_elements= 19;
        break;
		}
		//Chromapure skin
	case SKIN:
		{
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
            GenColors [ 0 ] = ColorRGBDisplay(100,87.67123288,76.71232877);
            GenColors [ 1 ] = ColorRGBDisplay(94.06392694,83.56164384,74.42922374);
            GenColors [ 2 ] = ColorRGBDisplay(93.15068493,80.82191781,70.3196347);
            GenColors [ 3 ] = ColorRGBDisplay(88.12785388,72.14611872,59.8173516);
            GenColors [ 4 ] = ColorRGBDisplay(89.9543379,76.25570776,59.8173516);
            GenColors [ 5 ] = ColorRGBDisplay(100,86.30136986,69.8630137);
            GenColors [ 6 ] = ColorRGBDisplay(89.9543379,72.14611872,56.16438356);
            GenColors [ 7 ] = ColorRGBDisplay(89.9543379,62.55707763,45.20547945);
            GenColors [ 8 ] = ColorRGBDisplay(90.4109589,62.10045662,42.92237443);
            GenColors [ 9 ] = ColorRGBDisplay(85.84474886,56.62100457,39.7260274);
            GenColors [ 10 ] = ColorRGBDisplay(80.82191781,58.90410959,48.40182648);
            GenColors [ 11 ] = ColorRGBDisplay(77.62557078,47.03196347,33.78995434);
            GenColors [ 12 ] = ColorRGBDisplay(73.05936073,42.46575342,28.76712329);
            GenColors [ 13 ] = ColorRGBDisplay(64.84018265,44.74885845,34.24657534);
            GenColors [ 14 ] = ColorRGBDisplay(94.06392694,78.53881279,78.99543379);
            GenColors [ 15 ] = ColorRGBDisplay(86.75799087,65.75342466,62.55707763);
            GenColors [ 16 ] = ColorRGBDisplay(72.60273973,48.40182648,42.92237443);
            GenColors [ 17 ] = ColorRGBDisplay(65.75342466,45.66210046,42.46575342);
            GenColors [ 18 ] = ColorRGBDisplay(68.03652968,39.26940639,31.96347032);
            GenColors [ 19 ] = ColorRGBDisplay(36.07305936,21.91780822,21.00456621);
            GenColors [ 20 ] = ColorRGBDisplay(79.45205479,51.59817352,26.02739726);
            GenColors [ 21 ] = ColorRGBDisplay(73.97260274,44.74885845,23.74429224);
            GenColors [ 22 ] = ColorRGBDisplay(43.83561644,25.57077626,22.37442922);
            GenColors [ 23 ] = ColorRGBDisplay(63.92694064,52.51141553,41.55251142);
        break;
		}
	case AXIS:
		{
			m_bRecalc = FALSE;
			GenColors [ 0 ] = ColorRGBDisplay(0,0,0);
			for (int i=0;i<10;i++) {GenColors [ i + 1 ] = ColorRGBDisplay( (i+1) * 10,	(i+1) * 10,	(i+1) * 10);}
			for (int i=0;i<10;i++) {GenColors [ i + 11 ] = ColorRGBDisplay( (i+1) * 10,	0,	0);}
			for (int i=0;i<10;i++) {GenColors [ i + 21 ] = ColorRGBDisplay( 0, (i+1) * 10,	0);}
			for (int i=0;i<10;i++) {GenColors [ i + 31] = ColorRGBDisplay( 0, 0, (i+1) * 10);}
			for (int i=0;i<10;i++) {GenColors [ i + 61 ] = ColorRGBDisplay( (i+1) * 10,	(i+1) * 10,	0);}
			for (int i=0;i<10;i++) {GenColors [ i + 41 ] = ColorRGBDisplay( 0, (i+1) * 10,	(i+1) * 10);}
			for (int i=0;i<10;i++) {GenColors [ i + 51] = ColorRGBDisplay( (i+1) * 10, 0, (i+1) * 10);}
			// black + 7 ramps x 10 fills indices 0..70 = 71 patches (the measure
			// loop reads 71); 70 here silently dropped yellow 100% from every
			// per-patch pass over the set.
			n_elements= 71;
        break;
		}
		//ColorCheckerSG 96 colors
    case CCSG:
        {
			constant_XYZ = TRUE;
			m_bRecalc = TRUE;
            GenColors [ 0 ] = ColorRGBDisplay(	100	,	100	,	100	);
            GenColors [ 1 ] = ColorRGBDisplay(	87.2146119	,	87.2146119	,	87.2146119	);
            GenColors [ 2 ] = ColorRGBDisplay(	77.1689498	,	77.1689498	,	77.1689498	);
            GenColors [ 3 ] = ColorRGBDisplay(	72.1461187	,	72.1461187	,	72.1461187	);
            GenColors [ 4 ] = ColorRGBDisplay(	67.1232877	,	67.1232877	,	67.1232877	);
            GenColors [ 5 ] = ColorRGBDisplay(	61.1872146	,	61.1872146	,	61.1872146	);
            GenColors [ 6 ] = ColorRGBDisplay(	56.1643836	,	56.1643836	,	56.1643836	);
            GenColors [ 7 ] = ColorRGBDisplay(	46.1187215	,	46.1187215	,	46.1187215	);
            GenColors [ 8 ] = ColorRGBDisplay(	42.0091324	,	42.0091324	,	42.0091324	);
            GenColors [ 9 ] = ColorRGBDisplay(	36.9863014	,	36.9863014	,	36.9863014	);
            GenColors [ 10 ] = ColorRGBDisplay(	32.8767123	,	32.8767123	,	32.8767123	);
            GenColors [ 11 ] = ColorRGBDisplay(	29.2237443	,	29.2237443	,	29.2237443	);
            GenColors [ 12 ] = ColorRGBDisplay(	21.0045662	,	21.0045662	,	21.0045662	);
            GenColors [ 13 ] = ColorRGBDisplay(	16.8949772	,	16.8949772	,	16.8949772	);
            GenColors [ 14 ] = ColorRGBDisplay(	0	,	0	,	0	);
            GenColors [ 15 ] = ColorRGBDisplay(	57.0776256	,	10.9589041	,	32.8767123	);
            GenColors [ 16 ] = ColorRGBDisplay(	29.2237443	,	17.8082192	,	27.8538813	);
            GenColors [ 17 ] = ColorRGBDisplay(	84.9315068	,	82.1917808	,	75.7990868	);
            GenColors [ 18 ] = ColorRGBDisplay(	43.8356164	,	25.1141553	,	15.0684932	);
            GenColors [ 19 ] = ColorRGBDisplay(	79.9086758	,	53.8812785	,	40.1826484	);
            GenColors [ 20 ] = ColorRGBDisplay(	35.1598174	,	43.8356164	,	51.1415525	);
            GenColors [ 21 ] = ColorRGBDisplay(	32.8767123	,	37.8995434	,	11.8721461	);
            GenColors [ 22 ] = ColorRGBDisplay(	50.2283105	,	46.1187215	,	57.0776256	);
            GenColors [ 23 ] = ColorRGBDisplay(	42.0091324	,	70.7762557	,	56.1643836	);
            GenColors [ 24 ] = ColorRGBDisplay(	100	,	78.0821918	,	59.8173516	);
            GenColors [ 25 ] = ColorRGBDisplay(	38.8127854	,	10.9589041	,	15.9817352	);
            GenColors [ 26 ] = ColorRGBDisplay(	74.8858447	,	11.8721461	,	29.2237443	);
            GenColors [ 27 ] = ColorRGBDisplay(	73.9726027	,	50.2283105	,	61.1872146	);
            GenColors [ 28 ] = ColorRGBDisplay(	42.9223744	,	35.1598174	,	53.8812785	);
            GenColors [ 29 ] = ColorRGBDisplay(	99.086758	,	78.0821918	,	70.7762557	);
            GenColors [ 30 ] = ColorRGBDisplay(	90.8675799	,	43.8356164	,	0	);
            GenColors [ 31 ] = ColorRGBDisplay(	24.2009132	,	31.0502283	,	56.1643836	);
            GenColors [ 32 ] = ColorRGBDisplay(	78.0821918	,	25.1141553	,	26.9406393	);
            GenColors [ 33 ] = ColorRGBDisplay(	31.9634703	,	15.0684932	,	31.9634703	);
            GenColors [ 34 ] = ColorRGBDisplay(	66.2100457	,	70.7762557	,	0	);
            GenColors [ 35 ] = ColorRGBDisplay(	91.7808219	,	58.9041096	,	0	);
            GenColors [ 36 ] = ColorRGBDisplay(	84.0182648	,	90.8675799	,	70.7762557	);
            GenColors [ 37 ] = ColorRGBDisplay(	79.9086758	,	0	,	8.2191781	);
            GenColors [ 38 ] = ColorRGBDisplay(	33.7899543	,	12.7853881	,	21.0045662	);
            GenColors [ 39 ] = ColorRGBDisplay(	46.1187215	,	11.8721461	,	43.8356164	);
            GenColors [ 40 ] = ColorRGBDisplay(	0	,	21.0045662	,	35.1598174	);
            GenColors [ 41 ] = ColorRGBDisplay(	73.9726027	,	85.8447489	,	72.1461187	);
            GenColors [ 42 ] = ColorRGBDisplay(	5.0228311	,	16.8949772	,	46.1187215	);
            GenColors [ 43 ] = ColorRGBDisplay(	26.0273973	,	54.7945205	,	15.9817352	);
            GenColors [ 44 ] = ColorRGBDisplay(	69.8630137	,	0	,	10.0456621	);
            GenColors [ 45 ] = ColorRGBDisplay(	96.803653	,	74.8858447	,	0	);
            GenColors [ 46 ] = ColorRGBDisplay(	75.7990868	,	26.0273973	,	47.9452055	);
            GenColors [ 47 ] = ColorRGBDisplay(	0	,	50.2283105	,	54.7945205	);
            GenColors [ 48 ] = ColorRGBDisplay(	90.8675799	,	79.9086758	,	74.8858447	);
            GenColors [ 49 ] = ColorRGBDisplay(	84.0182648	,	46.1187215	,	47.0319635	);
            GenColors [ 50 ] = ColorRGBDisplay(	74.8858447	,	0	,	15.0684932	);
            GenColors [ 51 ] = ColorRGBDisplay(	0	,	48.8584475	,	68.0365297	);
            GenColors [ 52 ] = ColorRGBDisplay(	32.8767123	,	59.8173516	,	68.0365297	);
            GenColors [ 53 ] = ColorRGBDisplay(	100	,	78.0821918	,	67.1232877	);
            GenColors [ 54 ] = ColorRGBDisplay(	74.8858447	,	84.0182648	,	75.7990868	);
            GenColors [ 55 ] = ColorRGBDisplay(	87.2146119	,	46.1187215	,	40.1826484	);
            GenColors [ 56 ] = ColorRGBDisplay(	94.0639269	,	20.0913242	,	15.0684932	);
            GenColors [ 57 ] = ColorRGBDisplay(	19.1780822	,	63.0136986	,	64.8401826	);
            GenColors [ 58 ] = ColorRGBDisplay(	0	,	22.8310502	,	26.9406393	);
            GenColors [ 59 ] = ColorRGBDisplay(	85.8447489	,	83.1050228	,	52.0547945	);
            GenColors [ 60 ] = ColorRGBDisplay(	100	,	40.1826484	,	0	);
            GenColors [ 61 ] = ColorRGBDisplay(	100	,	63.0136986	,	0	);
            GenColors [ 62 ] = ColorRGBDisplay(	0	,	22.8310502	,	20.0913242	);
            GenColors [ 63 ] = ColorRGBDisplay(	46.1187215	,	57.9908676	,	68.9497717	);
            GenColors [ 64 ] = ColorRGBDisplay(	85.8447489	,	47.9452055	,	27.8538813	);
            GenColors [ 65 ] = ColorRGBDisplay(	96.803653	,	67.1232877	,	48.8584475	);
            GenColors [ 66 ] = ColorRGBDisplay(	78.0821918	,	54.7945205	,	36.0730594	);
            GenColors [ 67 ] = ColorRGBDisplay(	56.1643836	,	36.0730594	,	20.0913242	);
            GenColors [ 68 ] = ColorRGBDisplay(	80.8219178	,	58.9041096	,	45.2054795	);
            GenColors [ 69 ] = ColorRGBDisplay(	63.0136986	,	33.7899543	,	12.7853881	);
            GenColors [ 70 ] = ColorRGBDisplay(	84.0182648	,	52.0547945	,	36.0730594	);
            GenColors [ 71 ] = ColorRGBDisplay(	78.0821918	,	69.8630137	,	0	);
            GenColors [ 72 ] = ColorRGBDisplay(	100	,	74.8858447	,	0	);
            GenColors [ 73 ] = ColorRGBDisplay(	0	,	63.0136986	,	56.1643836	);
            GenColors [ 74 ] = ColorRGBDisplay(	0	,	54.7945205	,	46.1187215	);
            GenColors [ 75 ] = ColorRGBDisplay(	82.1917808	,	53.8812785	,	41.0958904	);
            GenColors [ 76 ] = ColorRGBDisplay(	98.173516	,	59.8173516	,	45.2054795	);
            GenColors [ 77 ] = ColorRGBDisplay(	78.0821918	,	56.1643836	,	42.0091324	);
            GenColors [ 78 ] = ColorRGBDisplay(	78.9954338	,	54.7945205	,	42.0091324	);
            GenColors [ 79 ] = ColorRGBDisplay(	79.9086758	,	56.1643836	,	41.0958904	);
            GenColors [ 80 ] = ColorRGBDisplay(	47.9452055	,	29.2237443	,	15.0684932	);
            GenColors [ 81 ] = ColorRGBDisplay(	84.9315068	,	54.7945205	,	36.9863014	);
            GenColors [ 82 ] = ColorRGBDisplay(	72.1461187	,	56.1643836	,	9.1324201	);
            GenColors [ 83 ] = ColorRGBDisplay(	73.0593607	,	69.8630137	,	0	);
            GenColors [ 84 ] = ColorRGBDisplay(	25.1141553	,	21.0045662	,	14.1552511	);
            GenColors [ 85 ] = ColorRGBDisplay(	35.1598174	,	63.0136986	,	35.1598174	);
            GenColors [ 86 ] = ColorRGBDisplay(	0	,	53.8812785	,	31.0502283	);
            GenColors [ 87 ] = ColorRGBDisplay(	11.8721461	,	25.1141553	,	15.9817352	);
            GenColors [ 88 ] = ColorRGBDisplay(	22.8310502	,	63.0136986	,	42.9223744	);
            GenColors [ 89 ] = ColorRGBDisplay(	47.9452055	,	61.1872146	,	21.9178082	);
            GenColors [ 90 ] = ColorRGBDisplay(	20.0913242	,	53.8812785	,	10.0456621	);
            GenColors [ 91 ] = ColorRGBDisplay(	29.2237443	,	66.2100457	,	15.9817352	);
            GenColors [ 92 ] = ColorRGBDisplay(	78.9954338	,	52.0547945	,	16.8949772	);
            GenColors [ 93 ] = ColorRGBDisplay(	62.1004566	,	58.9041096	,	10.0456621	);
            GenColors [ 94 ] = ColorRGBDisplay(	64.8401826	,	73.0593607	,	0	);
            GenColors [ 95 ] = ColorRGBDisplay(	30.1369863	,	16.8949772	,	10.0456621	);
			n_elements= 96;
            break;
        }
    case USER:
        {//read in user defined colors
			if (s_userOverrideSet)
			{
				// Multi-set picker: drive colors come from the active set's stored
				// definition, decoded exactly like ReadColorsFromCsv decodes the file.
				n_elements = (int)s_userOverrideRows.size();
				if (n_elements > MAX_USER_CC_PATCH_SIZE)
					n_elements = MAX_USER_CC_PATCH_SIZE;
				for (int i = 0; i < n_elements; i++)
					GenColors[i] = ColorRGBDisplay(
						CsvCodeToPercent(s_userOverrideRows[i].r, s_userOverrideBits, s_userOverrideRange),
						CsvCodeToPercent(s_userOverrideRows[i].g, s_userOverrideBits, s_userOverrideRange),
						CsvCodeToPercent(s_userOverrideRows[i].b, s_userOverrideBits, s_userOverrideRange));
				m_bRecalc = false;   // USER never HDR-recalcs (same as the resolver reports)
				break;
			}
			CString userPath;
			ResolveCCSetPath(aCCMode, userPath, &m_bRecalc);   // USER -> module-dir usercolors.csv
			n_elements = ReadColorsFromCsv(GenColors, MAX_USER_CC_PATCH_SIZE, userPath);
            break;
        }

	case CM10SAT:  case CM10SAT75:  case CM4SAT:  case CM4SAT75:  case CM5SAT:
	case CM5SAT75:  case CM4LUM:  case CM5LUM:  case CM10LUM:  case CM6NB:
	case CMDNR:  case MASCIOR50:  case RANDOM250:  case RANDOM500:  case LG54016:
	case LG54017:  case LG100017:  case LG400017:  case LGUK65XX:  case LGOLEDV12018:
	case LGOLEDV22018:  case LGOLEDV32018:  case LGOLED102019:  case LGOLED222019:  case LGOLED102020:
	case LGOLED222020:  case LGOLED102021:  case LGOLED222021:
	{
		// File-backed predefined sets: path + HDR-recalc come from the shared resolver (one table).
		CString setPath;
		ResolveCCSetPath(aCCMode, setPath, &m_bRecalc);
		n_elements = ReadColorsFromCsv(GenColors, MAX_USER_CC_PATCH_SIZE, setPath);
		break;
	}
	}//switch
	if (n_elements < 0)
	{
		bOk = false;
		n_elements = 0;   // honest empty count on a failed/empty read: fabricating 24 unpopulated
		                  // patches diverges from GetCColors' numCC (0) and drives the CC/reference
		                  // loops past the target vectors -> the vector-subscript asserts.
	}

	//HDR mode target recalculation
	//Will recalc color checker and saturation based levels, luminance, random and user left as-is
	if ( (mode == 5 || mode == 7) && m_bRecalc )
	{
		CColor tempColor;
		for (int i=0; i<n_elements; i++)
		{

			//linearize
			double r = (GenColors[i][0]<=0.0||GenColors[i][0]>100.0)?min(max(GenColors[i][0],0),100):pow(GenColors[i][0] / 100.,2.22);
			double g = (GenColors[i][1]<=0.0||GenColors[i][1]>100.0)?min(max(GenColors[i][1],0),100):pow(GenColors[i][1] / 100.,2.22);
			double b = (GenColors[i][2]<=0.0||GenColors[i][2]>100.0)?min(max(GenColors[i][2],0),100):pow(GenColors[i][2] / 100.,2.22);

			//Constant XYZ - levels calculated to generate the same 709 XYZ values
			if (constant_XYZ)		
			{
				tempColor.SetRGBValue(ColorRGB(r,g,b),CColorReference(HDTV));
				if (mode == 5)
				{
					tempColor.SetX(tempColor.GetX() / m_HDRRefLevel); //50.23% 8-bit reference for HDR-10
					tempColor.SetY(tempColor.GetY() / m_HDRRefLevel);
					tempColor.SetZ(tempColor.GetZ() / m_HDRRefLevel);
				}
			}
			else
				// pseudo-spaces: the patch tables are inner-space (P3/709)
				// signals; set in the inner space so the transport read below
				// remaps them into the container, matching GetRefCC24Sat's
				// reference model.
				tempColor.SetRGBValue(ColorRGB(r,g,b),(colorReference.m_standard==UHDTV3||colorReference.m_standard==UHDTV4)?ContainerInnerReference(colorReference):colorReference);

			// Read in the TRANSPORT container (ContainerTransportReference, which
			// carries the active white) - not plain CColorReference(UHDTV2), whose
			// fixed D65 diverges from GetRefCC24Sat's reference under a custom
			// pseudo-space white.
			ColorRGB aRGBColor = tempColor.GetRGBValue((colorReference.m_standard==UHDTV3||colorReference.m_standard==UHDTV4)?ContainerTransportReference(colorReference):colorReference);
			
			r = (aRGBColor[0]<=0.0||aRGBColor[0]>1.0)?min(max(aRGBColor[0],0),1):getL_EOTF(aRGBColor[0], noDataColor, noDataColor,0.0,0.0,-1*mode);
			g = (aRGBColor[1]<=0.0||aRGBColor[1]>1.0)?min(max(aRGBColor[1],0),1):getL_EOTF(aRGBColor[1], noDataColor, noDataColor,0.0,0.0,-1*mode);
			b = (aRGBColor[2]<=0.0||aRGBColor[2]>1.0)?min(max(aRGBColor[2],0),1):getL_EOTF(aRGBColor[2], noDataColor, noDataColor,0.0,0.0,-1*mode);

			// Re-quantize once to the native code grid (see GenerateSaturationColors).
			// r/g/b are 0..1 here. Grid follows the active bit depth AND range:
			// 219/255 (8-bit limited/full), 876/1023 (10-bit); the 8-bit limited
			// branch keeps the historical /2.19 form (T4 guards it). The 1e-9
			// tie-breaker matches SnapToVideoGrid so signal and reference round
			// exact half-code ties identically (T9 guards the equivalence).
			if ( b10bit || !is16_235 )
			{
				const double grid = b10bit ? ( is16_235 ? 876. : 1023. ) : 255.;
				GenColors[i][0] = floor( r * grid + 0.5 + 1e-9 ) / grid * 100.;
				GenColors[i][1] = floor( g * grid + 0.5 + 1e-9 ) / grid * 100.;
				GenColors[i][2] = floor( b * grid + 0.5 + 1e-9 ) / grid * 100.;
			}
			else
			{
				GenColors[i][0] = floor( (r * 219.) + 0.5 + 1e-9 ) / 2.19;
				GenColors[i][1] = floor( (g * 219.) + 0.5 + 1e-9 ) / 2.19;
				GenColors[i][2] = floor( (b * 219.) + 0.5 + 1e-9 ) / 2.19;
			}

		}
	}
	else if ( colorReference.m_standard == UHDTV3 || colorReference.m_standard == UHDTV4 )
	{
		// Pseudo-spaces (P3 or Rec.709 inside a BT.2020 container): the patch
		// tables above are inner-space signals, but the wire carries the
		// transport (BT.2020) encoding, so decode with the active transfer
		// function (2.22 SDR, pure PQ for HDR-10, HLG inverse OETF), remap
		// inner->transport, re-encode and quantize on the native per-range
		// grid with SnapToVideoGrid so reference == signal (shared 1e-9
		// tie-breaker). GetRefCC24Sat models the identical chain; without the
		// remap the display renders 2020-gamut colors against inner targets.
		// The PQ decode passes m_TargetMaxL = 10000 explicitly: the default
		// (700) would silently tone-clip the wire, and the remap must be a
		// lossless signal round trip - clipping belongs to the display model
		// (sensor/reference decode), never to pattern generation. getL_EOTF
		// (+5) returns 1.0 = 100 nits while the -5 encoder expects 1.0 =
		// 10000 nits, hence the /100. HLG remaps in SCENE-linear light via the
		// display-independent inverse OETF (HLG_SignalToScene) and re-encodes
		// with the pure OETF (case -7); the display-dependent OOTF stays in
		// the sensor/reference decode.
		CColor tempColor;
		bool isPQ = ( mode == 5 ), isHLG = ( mode == 7 );
		for (int i = 0; i < n_elements; i++)
		{
			ColorRGB rgb;
			for (int ch = 0; ch < 3; ch++)
			{
				double v = (GenColors[i][ch] <= 0.0) ? 0.0 : ((GenColors[i][ch] >= 100.0) ? 1.0 : GenColors[i][ch] / 100.);
				if ( isPQ )
					rgb[ch] = (v <= 0.0) ? 0.0 : getL_EOTF(v, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
				else if ( isHLG )
					rgb[ch] = HLG_SignalToScene(v);
				else
					rgb[ch] = (v <= 0.0 || v >= 1.0) ? v : pow(v, 2.22);
			}

			tempColor.SetRGBValue(rgb, ContainerInnerReference(colorReference));
			ColorRGB aRGBColor = tempColor.GetRGBValue(ContainerTransportReference(colorReference));

			for (int ch = 0; ch < 3; ch++)
			{
				// inner gamut fits inside the 2020 container; clamp only matrix dust
				double q;
				if ( isPQ )
				{
					double lin = max(aRGBColor[ch], 0.0);
					q = (lin <= 0.0) ? 0.0 : getL_EOTF(lin, noDataColor, noDataColor, 0.0, 0.0, -5);
					q = min(max(q, 0.0), 1.0);
				}
				else if ( isHLG )
				{
					double lin = min(max(aRGBColor[ch], 0.0), 1.0);
					q = (lin <= 0.0) ? 0.0 : getL_EOTF(lin, noDataColor, noDataColor, 0.0, 0.0, -7);
					q = min(max(q, 0.0), 1.0);
				}
				else
				{
					q = min(max(aRGBColor[ch], 0.0), 1.0);
					q = (q <= 0.0 || q >= 1.0) ? q : pow(q, 1.0 / 2.22);
				}
				GenColors[i][ch] = SnapToVideoGrid(q, b10bit, is16_235) * 100.;
			}
		}
	}

	return bOk;
}

void GenerateSaturationColors (const CColorReference& colorReference, ColorRGBDisplay* GenColors, int nSteps, bool bRed, bool bGreen, bool bBlue, int mode, double stimLevel, bool b10bit, bool is16_235)
{
	//use fully saturated space if user has special color space modes set
	//UHDTV pseudo-spaces XYZ is set in original space and mapped to BT.2020
	int m_cRef=colorReference.m_standard;
	CColorReference cRef=((m_cRef==HDTVa  || m_cRef==HDTVb)?CColorReference(HDTV):ContainerInnerReference(colorReference));

	// Retrieve color luminance coefficients matching actual reference
    const double KR = cRef.GetRedReferenceLuma (true);  
    const double KG = cRef.GetGreenReferenceLuma (true);
    const double KB = cRef.GetBlueReferenceLuma (true); 
    double K = ( bRed ? KR : 0.0 ) + ( bGreen ? KG : 0.0 ) + ( bBlue ? KB : 0.0 );

    // Compute vector between neutral gray and saturated color in CIExy space
    ColorRGB Clr1;
    double	xstart, ystart, xend, yend;

    // Retrieve gray xy coordinates
    ColorxyY whitexyY(cRef.GetWhite());
    xstart = whitexyY[0];
    ystart = whitexyY[1];

    // Define target color in RGB mode
    Clr1[0] = ( bRed ? 1.0 : 0.0 );
    Clr1[1] = ( bGreen ? 1.0 : 0.0 );
    Clr1[2] = ( bBlue ? 1.0 : 0.0 );

    // Compute xy coordinates of 100% saturated color
    ColorXYZ Clr2(Clr1, cRef);

    ColorxyY Clr3(Clr2);
    xend=Clr3[0];
    yend=Clr3[1];

    for ( int i = 0; i < nSteps ; i++ )
    {
        double	clr, comp;

        if ( i == 0 )
        {
            clr = K;
            comp = K;
        }
        else if ( i == nSteps - 1 )
        {
            clr = 1.0;
            comp = 0.0;
        }
        else
        {
            double x, y;

            x = xstart + ( (xend - xstart) * (double) i / (double) (nSteps - 1) );
            y = ystart + ( (yend - ystart) * (double) i / (double)(nSteps - 1) );

            ColorxyY UnsatClr_xyY(x,y,K);
            ColorXYZ UnsatClr(UnsatClr_xyY);

            ColorRGB UnsatClr_rgb(UnsatClr, cRef);

            // Both components are theoretically equal, get medium value
            clr = ( ( ( bRed ? UnsatClr_rgb[0] : 0.0 ) + ( bGreen ? UnsatClr_rgb[1] : 0.0 ) + ( bBlue ? UnsatClr_rgb[2] : 0.0 ) ) / (double) ( bRed + bGreen + bBlue ) );
            comp = ( ( K - ( K * (double) clr ) ) / ( 1.0 - K ) );

            if ( clr < 0.0 )
            {
                clr = 0.0;
            }
            else if ( clr > 1.0 )
            {
                clr = 1.0;
            }
            if ( comp < 0.0 )
            {
                comp = 0.0;
            }
            else if ( comp > 1.0 )
            {
                comp = 1.0;
            }
        }

		// adjust "color gamma"
		// here we use encoding gamma of 1 / 2.22 for SDR and targets get adjusted for user gamma: Targets assume all generated RGB triplets @2.22 gamma
		CColor aColor;

		ColorRGB rgbColor(( bRed ? clr : comp ), ( bGreen ? clr : comp ), ( bBlue ? clr : comp ));

		if (m_cRef == UHDTV3 || m_cRef == UHDTV4)
		{
			if (m_cRef == UHDTV3)
				aColor.SetRGBValue(rgbColor, ContainerInnerReference(colorReference));
			else
				aColor.SetRGBValue(rgbColor, ContainerInnerReference(colorReference));

			if (mode == 5)
			{
				aColor.SetX(aColor.GetX() / m_HDRRefLevel );
				aColor.SetY(aColor.GetY() / m_HDRRefLevel );
				aColor.SetZ(aColor.GetZ() / m_HDRRefLevel );
			}
			rgbColor = aColor.GetRGBValue(ContainerTransportReference(colorReference));
		}
		else
		{
			aColor.SetRGBValue(rgbColor, colorReference);
			if (mode == 5)
			{
				aColor.SetX(aColor.GetX() / m_HDRRefLevel );
				aColor.SetY(aColor.GetY() / m_HDRRefLevel );
				aColor.SetZ(aColor.GetZ() / m_HDRRefLevel );
			}
			rgbColor = aColor.GetRGBValue(colorReference);
		}

		if (mode == 5 || mode == 7)
		{
				rgbColor[0] = 100.0 * ( (rgbColor[0]<=0.0||rgbColor[0]>1.0)?min(max(rgbColor[0],0),1):getL_EOTF(rgbColor[0], noDataColor, noDataColor, 2.4, 0.9, -1*mode));
				rgbColor[1] = 100.0 * ( (rgbColor[1]<=0.0||rgbColor[1]>1.0)?min(max(rgbColor[1],0),1):getL_EOTF(rgbColor[1], noDataColor, noDataColor, 2.4, 0.9, -1*mode));
				rgbColor[2] = 100.0 * ( (rgbColor[2]<=0.0||rgbColor[2]>1.0)?min(max(rgbColor[2],0),1):getL_EOTF(rgbColor[2], noDataColor, noDataColor, 2.4, 0.9, -1*mode));
		}
		else
		{
			rgbColor[0] = 100.0 * ( (rgbColor[0]<=0.0||rgbColor[0]>=1.0)?min(max(rgbColor[0],0),1):pow(rgbColor[0], 1.0 / 2.22) );
			rgbColor[1] = 100.0 * ( (rgbColor[1]<=0.0||rgbColor[1]>=1.0)?min(max(rgbColor[1],0),1):pow(rgbColor[1], 1.0 / 2.22) );
			rgbColor[2] = 100.0 * ( (rgbColor[2]<=0.0||rgbColor[2]>=1.0)?min(max(rgbColor[2],0),1):pow(rgbColor[2], 1.0 / 2.22) );
		}

		// stimulus level scales the encoded (signal-domain) pattern, so a 50%
		// level sweep drives the same hues at half signal amplitude
		if ( stimLevel < 1.0 )
		{
			rgbColor[0] *= stimLevel;
			rgbColor[1] *= stimLevel;
			rgbColor[2] *= stimLevel;
		}

		// Quantize once to the native code grid so the stored triplet is exactly
		// what gets sent (reference == signal), for the active bit depth AND
		// range: 219 limited / 255 full (8-bit), 876 limited / 1023 full
		// (10-bit) - matching the wire encoders, never a limited->full stretch.
		// The 8-bit limited branch keeps the historical /2.19 form (ColorMathTest
		// T4 guards it). The 1e-9 tie-breaker matches SnapToVideoGrid so signal
		// and reference round exact half-code ties identically (T9 guards the
		// equivalence): matrix dust must not leave the signal one code below
		// the snapped reference.
		if ( b10bit || !is16_235 )
		{
			const double grid = b10bit ? ( is16_235 ? 876. : 1023. ) : 255.;
			rgbColor[0] = floor( rgbColor[0] / 100. * grid + 0.5 + 1e-9 ) / grid * 100.;
			rgbColor[1] = floor( rgbColor[1] / 100. * grid + 0.5 + 1e-9 ) / grid * 100.;
			rgbColor[2] = floor( rgbColor[2] / 100. * grid + 0.5 + 1e-9 ) / grid * 100.;
		}
		else
		{
			rgbColor[0] = floor( (rgbColor[0] / 100. * 219.) + 0.5 + 1e-9 ) / 2.19;
			rgbColor[1] = floor( (rgbColor[1] / 100. * 219.) + 0.5 + 1e-9 ) / 2.19;
			rgbColor[2] = floor( (rgbColor[2] / 100. * 219.) + 0.5 + 1e-9 ) / 2.19;
		}

		GenColors [ i ] = ColorRGBDisplay( rgbColor[0], rgbColor[1], rgbColor[2] );
        
    }
}

Matrix ComputeConversionMatrix3Colour(const ColorXYZ measures[3], const ColorXYZ references[3])
{
    Matrix measuresXYZ(measures[0]);
    measuresXYZ.CMAC(measures[1]);
    measuresXYZ.CMAC(measures[2]);

    Matrix referencesXYZ(references[0]);
    referencesXYZ.CMAC(references[1]);
    referencesXYZ.CMAC(references[2]);

    if(measuresXYZ.Determinant() == 0) // check that reference matrix is inversible
    {
        throw std::logic_error("Can't invert measures matrix");
    }

    // Use only primary colors to compute transformation matrix
    Matrix result = referencesXYZ*measuresXYZ.GetInverse();
    return result;
}

void ComputeBodnerThreeMatrices(const ColorXYZ measuresRGBW[4], const ColorXYZ referencesRGBW[4], Matrix outRawMatrix[3], Matrix outCalMatrix[3])
{
    // Sub-gamut triples, sharing the white primary: rgw, gbw, rbw
    static const int subGamutIndices[3][2] = { {0,1}, {1,2}, {0,2} };

    for ( int k = 0; k < 3; k++ )
    {
        int i1 = subGamutIndices[k][0];
        int i2 = subGamutIndices[k][1];

        ColorXYZ measuresTriple[3]   = { measuresRGBW[i1],   measuresRGBW[i2],   measuresRGBW[3] };
        ColorXYZ referencesTriple[3] = { referencesRGBW[i1], referencesRGBW[i2], referencesRGBW[3] };

        Matrix rawXYZ(measuresTriple[0]);
        rawXYZ.CMAC(measuresTriple[1]);
        rawXYZ.CMAC(measuresTriple[2]);

        if ( rawXYZ.Determinant() == 0 )
        {
            throw std::logic_error("Can't invert Bodner sub-gamut raw matrix");
        }

        outRawMatrix[k] = rawXYZ;
        outCalMatrix[k] = ComputeConversionMatrix3Colour(measuresTriple, referencesTriple);
    }
}

ColorXYZ SelectAndApplyBodnerMatrix(const ColorXYZ& rawXYZ, const Matrix rawMatrix[3], const Matrix calMatrix[3])
{
    Matrix rawInv[3];
    bool rawOk[3];
    for ( int k = 0; k < 3; k++ )
    {
        rawOk[k] = ( rawMatrix[k].Determinant() != 0 );
        rawInv[k] = rawOk[k] ? rawMatrix[k].GetInverse() : Matrix::IdentityMatrix(3);
    }
    return SelectAndApplyBodnerMatrixInv(rawXYZ, rawInv, rawOk, calMatrix);
}

ColorXYZ SelectAndApplyBodnerMatrixInv(const ColorXYZ& rawXYZ, const Matrix rawInv[3], const bool rawInvertible[3], const Matrix calMatrix[3])
{
    double worstNegativeSum = -1.0;
    int bestSubGamut = 0;

    for ( int k = 0; k < 3; k++ )
    {
        if ( !rawInvertible[k] )
            continue;

        Matrix drive = rawInv[k] * rawXYZ;

        double negativeSum = 0.0;
        for ( int row = 0; row < 3; row++ )
        {
            if ( drive(row,0) < 0.0 )
                negativeSum += -drive(row,0);
        }

        if ( negativeSum == 0.0 )
        {
            // All drive values non-negative: rawXYZ falls inside this sub-gamut.
            return ColorXYZ(calMatrix[k] * rawXYZ);
        }

        // Fallback tie-break (not specified verbatim by the paper for the
        // multi-negative case): remember the sub-gamut whose drive values are
        // least negative overall, in case no sub-gamut matches cleanly.
        if ( worstNegativeSum < 0.0 || negativeSum < worstNegativeSum )
        {
            worstNegativeSum = negativeSum;
            bestSubGamut = k;
        }
    }

    return ColorXYZ(calMatrix[bestSubGamut] * rawXYZ);
}

Matrix ComputeConversionMatrix(const ColorXYZ measures[3], const ColorXYZ references[3], const ColorXYZ & WhiteTest, const ColorXYZ & WhiteRef, bool	bUseOnlyPrimaries, bool bScaleLuminance)
{
    if (!WhiteTest.isValid() || !WhiteRef.isValid() || bUseOnlyPrimaries)
    {
        return ComputeConversionMatrix3Colour(measures, references);
    }

    // implement algorithm from :
    // http://www.avsforum.com/avs-vb/attachment.php?attachmentid=246852&d=1337250619

    // get the inputs as xyz
    Matrix measuresxyz = Colorxyz(measures[0]);
    measuresxyz.CMAC(Colorxyz(measures[1]));
    measuresxyz.CMAC(Colorxyz(measures[2]));
    Matrix referencesxyz = Colorxyz(references[0]);
    referencesxyz.CMAC(Colorxyz(references[1]));
    referencesxyz.CMAC(Colorxyz(references[2]));
    Colorxyz whiteMeasurexyz(WhiteTest);
    Colorxyz whiteReferencexyz(WhiteRef);

    Matrix RefWhiteGain(referencesxyz.GetInverse() * whiteReferencexyz);
    Matrix MeasWhiteGain(measuresxyz.GetInverse() * whiteMeasurexyz);

    // Transform component gain matrix into a diagonal matrix
    Matrix kr(0.0,3,3);
    kr(0,0) = RefWhiteGain(0,0);
    kr(1,1) = RefWhiteGain(1,0);
    kr(2,2) = RefWhiteGain(2,0);

    // Transform component gain matrix into a diagonal matrix
    Matrix km(0.0,3,3);
    km(0,0) = MeasWhiteGain(0,0);
    km(1,1) = MeasWhiteGain(1,0);
    km(2,2) = MeasWhiteGain(2,0);

    // Compute component distribution for reference white
    Matrix N(referencesxyz * kr);

    // Compute component distribution for measured white
    Matrix M(measuresxyz * km);

    // Compute transformation matrix (this core is the NIST Four-Color Method /
    // FCMM: pure chromaticity, independent of Y).
    Matrix transform(N * M.GetInverse());

    // Optional luminance correction from the FCMM paper's conclusion: scale the
    // matrix so the corrected white luminance matches the reference. Skipped for
    // CALIB_FCMM_NO_LUM, which keeps the method strictly chromaticity-based.
    if ( bScaleLuminance )
    {
        // find out error adjustment in white value with this matrix
        ColorXYZ testResult(transform * WhiteTest);
        double errorAdjustment(WhiteRef[1] / testResult[1]);

        // and scale the matrix with this value
        transform *= errorAdjustment;
    }

    return transform;
}

// PGenerator (rPI) emission quantizers (10-bit plan PR 3).
// bits=8 reproduces the legacy DisplayRGBColorrPI math EXACTLY (locked by
// tests/ColorMathTest T5): patch limited = floor(pct/100*219+16.5) clamped
// 0..235; patch full = floor(pct/100*255+0.5) clamped 0..255. The 10-bit
// forms are the direct analogs (limited 64..940 = 876 steps, full 0..1023).
int PiPercentToCode ( double percent, bool is16_235, int bits )
{
    int code;
    if ( bits == 10 )
    {
        if ( is16_235 )
        {
            code = (int) floor ( percent / 100.0 * 876.0 + 64.5 );
            // Ceiling is the code max (not legal white 940): pass super-white / WTW.
            // Legal CSV patchsets import-clamp to <=100%, so in practice this passes the
            // Extended CSV super-white; a degenerate HDR near-white sweep (no measured
            // white, tone-map on) can also reach here on the rPI path.
            code = ( code < 0 ) ? 0 : ( ( code > 1023 ) ? 1023 : code );
        }
        else
        {
            code = (int) floor ( percent / 100.0 * 1023.0 + 0.5 );
            code = ( code < 0 ) ? 0 : ( ( code > 1023 ) ? 1023 : code );
        }
        return code;
    }
    if ( is16_235 )
    {
        code = (int) floor ( percent / 100.0 * 219.0 + 16.5 );
        // Ceiling is the code max (not legal white 235): pass super-white / WTW (Extended).
        // Legal CSV patchsets import-clamp to <=100%, so in practice this passes the Extended
        // CSV super-white; a degenerate HDR near-white sweep (no measured white, tone-map on)
        // can also reach here on the rPI path.
        code = ( code < 0 ) ? 0 : ( ( code > 255 ) ? 255 : code );
    }
    else
    {
        code = (int) floor ( percent / 100.0 * 255.0 + 0.5 );
        code = ( code < 0 ) ? 0 : ( ( code > 255 ) ? 255 : code );
    }
    return code;
}

// APL background values: the caller computes the surround in the legacy
// 8-bit full-range domain (0..255 double). bits=8 keeps the legacy wire
// values EXACTLY (limited = floor(v/255*219+16.5); full = plain (int)
// truncation, as DisplayRGBColorrPI always did). bits=10 rescales into the
// 10-bit grid.
int PiBackground8ToCode ( double v255, bool is16_235, int bits )
{
    int code;
    if ( bits == 10 )
    {
        if ( is16_235 )
        {
            code = (int) floor ( v255 / 255.0 * 876.0 + 64.5 );
            code = ( code < 0 ) ? 0 : ( ( code > 940 ) ? 940 : code );
        }
        else
        {
            code = (int) floor ( v255 / 255.0 * 1023.0 + 0.5 );
            code = ( code < 0 ) ? 0 : ( ( code > 1023 ) ? 1023 : code );
        }
        return code;
    }
    if ( is16_235 )
        code = (int) floor ( v255 / 255.0 * 219.0 + 16.5 );
    else
        code = (int) v255;
    code = ( code < 0 ) ? 0 : ( ( code > 255 ) ? 255 : code );
    return code;
}

// The native code grid for the active bit depth AND range: 219 limited /
// 255 full (8-bit), 876 limited / 1023 full (10-bit). The ONE definition,
// shared by the wire quantizer (SnapToVideoGrid) and the grayscale ramp
// (ArrayIndexToGrayLevel / GrayLevelToGrayProp): the ramp, the patch
// generators, the dE references and the simulated sensor must all quantize
// against the SAME grid, or a full-range wire re-snaps to 255/1023 under a
// reference still living on 219/876 (the /accuracytest FAM_GRAY GRID_FULL
// gap, <= ~0.4 dE).
static double VideoCodeGrid ( bool b10bit, bool is16_235 )
{
    return b10bit ? ( is16_235 ? 876. : 1023. ) : ( is16_235 ? 219. : 255. );
}

// Snap a normalized 0..1 signal value to the native code grid for the active
// bit depth AND range, so a deltaE reference lands on the exact code the patch
// generators emit (reference == signal) with a SINGLE rounding - never a
// limited->full stretch. 8-bit limited is the historic 219 form, byte-for-byte.
// The 1e-9 tie-breaker makes exact half-code inputs round UP deterministically
// on every path. Nominal levels sit exactly on rounding ties (50% * 219 = 109.5):
// a directly-quantized signal computes the tie exactly and rounds up, but a
// reference that reached the same value through a linearize->XYZ->re-encode
// round trip carries ~1e-16 matrix dust and can land a full code lower. The
// epsilon absorbs that dust so both sides agree; it is far below any real
// signal difference (half a 10-bit full-range code is ~5e-4).
double SnapToVideoGrid ( double v, bool b10bit, bool is16_235 )
{
    const double grid = VideoCodeGrid ( b10bit, is16_235 );
    return floor( v * grid + 0.5 + 1e-9 ) / grid;
}

// HLG inverse OETF: signal (0..1) -> scene-linear (0..1). Display-INDEPENDENT
// (the OOTF / display white / system gamma live in getL_EOTF case 7). This is
// the half the pseudo-space remap needs: a P3/709-in-2020 patch can be taken
// to scene-linear, remapped inner -> transport, and re-encoded with the pure
// OETF (case -7) without knowing anything about the display. Constants and
// piecewise form mirror getL_EOTF's case 7 exactly.
double HLG_SignalToScene ( double v )
{
	const double a = 0.17883277, b = 1.0 - 4 * a, c = 0.5 - a * log(4 * a);
	if ( v <= 0.0 )
		return 0.0;
	if ( v <= 0.5 )
		return v * v / 3.0;
	return ( exp( ( v - c ) / a ) + b ) / 12.0;
}

// The near-black and near-white log charts plot, for the reference curve and
// for every measured point, log ( Y relative to white ) / log ( level ). The
// reference (NearBlackHistoView / NearWhiteHistoView UpdateGraph) evaluates its
// level as ( valx + GammaOffset ) / ( 1 + GammaOffset ) when its mode - the
// GammaOffsetType, 99 under the sRGB standard - is below 4, and as valx
// otherwise; ComputeGammaAndOffset gives a non-zero offset only for types 2
// and 3 (the camera gammas), so those are the modes where a point's level is
// not its own proportion. The gamma chart applies the same offset to its
// measured points (GammaHistoView, valxprime).
double PointGammaEffectiveOffset ( int gammaOffsetType, bool sRGBStandard, double fittedOffset )
{
	const int mode = sRGBStandard ? 99 : gammaOffsetType;
	return ( mode < 4 ) ? fittedOffset : 0.0;
}

// ( prop + offset ) / ( 1 + offset ): with offset 0 exactly prop, bit for bit.
double PointGammaLevel ( double prop, double offset )
{
	return ( prop + offset ) / ( 1.0 + offset );
}

// A measured point of a near-chart log trace in the reference curve's own
// definition: log ( y / yWhite ) / log ( L ( v ) / L ( vWhite ) ), L =
// PointGammaLevel. The reference beside it plots log ( val ) / log ( valx ),
// val relative to the gray scale's 100% reading and valx the absolute level:
// so with that white, vWhite = 1. FALSE (no point) without a white > 0, where
// v is not inside ( 0, 1 ) - a 100% patch below the top (clip column 102) has
// log ( 1 ) = 0, and the reference drops it too - where vWhite is not inside
// ( 0, 1 ], and where the value is not finite.
bool NearChartPointGamma ( double y, double v, double yWhite, double vWhite, double offset, double * pGamma )
{
	if ( ! ( yWhite > 0.0 && _finite ( yWhite ) ) || ! ( v > 0.0 && v < 1.0 ) || ! ( vWhite > 0.0 && vWhite <= 1.0 ) )
		return false;
	const double g = log ( y / yWhite ) / log ( PointGammaLevel ( v, offset ) / PointGammaLevel ( vWhite, offset ) );
	if ( ! _finite ( g ) )
		return false;
	*pGamma = g;
	return true;
}

// The two gray-ramp quantizers below select their grid via VideoCodeGrid (see
// SnapToVideoGrid above). Their legacy limited-range forms carried the black
// offset explicitly (floor(x + 16.5) - 16.0, and 64.5 / 64.0 at 10 bits).
// Since 16 and 64 are integers, floor(x + 16.5) - 16 == floor(x + 0.5)
// exactly, so the offset is a no-op that only ever described the limited grid;
// full range needs no offset at all. Dropping it leaves every limited-range
// value byte-identical (pinned by the ColorMathTest T2/T3 goldens) and makes
// the full-range form fall out.

double ArrayIndexToGrayLevel ( int nCol, int nSize, bool m_bUseRoundDown, bool m_b10bit, bool is16_235 )
{
    // Gray percent: return a value between 0 and 100 corresponding to whole number level based on
	// normal rounding (GCD disk), round down (AVSHD disk)
	// 10-bit target levels used for HDR/Ryan Mascior's disk
	if ( nSize < 2 )
		return 0.0;						// a one-point scale has no ramp; avoid /0

	const double grid = VideoCodeGrid ( m_b10bit, is16_235 );
	const double v = (double)nCol / (double)(nSize-1) * grid;

	// Round-down is the AVSHD disc's truncating quantizer. It applies to the
	// active grid like any other. Two separate mechanisms keep it on the
	// historic 219 grid in practice: RefreshUse10bitLevels() forces is16_235 =
	// TRUE for the manual (disc) generator, and the General property page only
	// enables the round-down checkbox on that generator (non-PQ), forcing the
	// 10-bit checkbox off alongside it. The flag does persist in the registry,
	// so a stale round-down can survive a generator switch until that page is
	// next opened - it then truncates on the new wire's own grid, which is
	// exactly the grid-follows-wire convention this file establishes.
	if (m_bUseRoundDown)
		return ( floor(v) / grid * 100.0 );

	return ( floor(v + 0.5) / grid * 100.0 );
}

double GrayLevelToGrayProp ( double Level, bool m_bUseRoundDown, bool m_b10bit, bool is16_235 )
{
    // Gray Level: return a value between 0 and 1 based on percentage level input
    //    normal rounding (GCD disk), round down (AVSHD disk)
	const double grid = VideoCodeGrid ( m_b10bit, is16_235 );
	const double v = Level / 100.0 * grid;

	if (m_bUseRoundDown)
		return floor(v) / grid;

	return floor(v + 0.5) / grid;
}

// ---- Where an existing gray reading sits on a gray-level axis ----
//
// THE RULE. Every place that describes a gray, near-black or near-white reading
// that already exists - the charts, the grid's labels, references, delta E and
// gamma, ComputeGammaAndOffset - places it at the drive its wire stamp records,
// and ONLY when the stamp says realDrive: a generator recorded displaying
// exactly this stimulus and nothing else reached the screen until the reading
// ended (WireSetup.h). In every other case the reading is placed at its slot's
// level on the current grid, exactly as before the stamp existed:
//   - no stamp: every file written before the stamp;
//   - realDrive false: the reading was not of a patch HCFR displayed - the 0.5%
//     and 50.196% placeholders the continuous and single measures store, the
//     manual (disc) and external generators;
//   - a real drive with unequal channels (stimulus or codes): the stamp says
//     that is what was sent, so it is no gray patch and has no gray level.
// No tolerance, no grid test and no neutrality guess: the stamp is a fact or it
// is absent.
//
// WHICH NUMBER. When the stamp carries the codes HCFR computed (GDI, the test
// window, PGenerator), the level is the code decoded on the stamp's OWN
// encoding: (code - black) / (white - black), with black/white 0/255 or 16/235
// at 8 bits and 0/1023 or 64/940 at 10 bits. That is the exact value the
// current grid gives the same code (GrayLevelToGrayProp returns code/grid), so
// a document viewed on the setup it was measured on is described bit for bit
// as before. When the stamp has no codes (madVR and Chromecast take a 0..1
// fraction and quantize themselves; the overlay is YUY2) the level is the
// stored stimulus itself, stimulus / 100: the fraction those outputs were
// handed. Codes that are present but cannot be decoded (bits or range unknown)
// are a stamp that does not say what was sent: the slot level is used.
//
// THE AXIS. Every gray-level axis is a percentage of the signal range, black
// code to white code, on whatever encoding carried the patch. So the decoded
// level goes on the axis as it is, whatever the CURRENT range and bit depth
// are: the full-range code 242 is 94.902% (242/255) when the document is
// viewed with the limited range selected, and the limited code 224 is 94.977%
// (208/219) when it is viewed with full range selected. It is never
// re-quantized onto the current grid (that is what moved the near-white points
// of a full-range document onto 94.98/95.89/96.80/98.17/99.09% under limited,
// a zigzag), and its reference value is evaluated at the same proportion.
// The decode uses encodingRange - the mapping HCFR applied - and never
// deviceRange. In the correct limited setup with a PGenerator (HCFR limited,
// TV limited, PGenerator output full) HCFR sends 16..235 codes through a
// full-range pipe and the TV reads 16 as black and 235 as white: the stamp is
// encodingRange limited / deviceRange full, and the level is (code - 16) / 219.
static bool WireCodeToProp ( int code, int bits, int range, double * pProp )
{
	double black, white;
	if ( bits == 8 )
	{
		if ( range == WIRE_RANGE_FULL )			{ black = 0.0;  white = 255.0; }
		else if ( range == WIRE_RANGE_LIMITED )	{ black = 16.0; white = 235.0; }
		else return false;
	}
	else if ( bits == 10 )
	{
		if ( range == WIRE_RANGE_FULL )			{ black = 0.0;  white = 1023.0; }
		else if ( range == WIRE_RANGE_LIMITED )	{ black = 64.0; white = 940.0; }
		else return false;
	}
	else
		return false;
	*pProp = ( (double) code - black ) / ( white - black );
	return true;
}

bool ReadingWireGrayProp ( const CColor & aReading, double * pProp )
{
	if ( ! aReading.HasWireSetup () || ! aReading.HasStimulusValue () )
		return false;
	const CColorWireSetup w = aReading.GetWireSetup ();
	if ( ! w.realDrive )
		return false;							// not a patch HCFR displayed
	const ColorRGBDisplay s = aReading.GetStimulusValue ();
	if ( ! ( s[0] == s[1] && s[1] == s[2] ) )
		return false;							// a colored patch: no gray level

	const bool anyCode = ( w.wireCode[0] >= 0 || w.wireCode[1] >= 0 || w.wireCode[2] >= 0 );
	if ( ! anyCode )
	{
		*pProp = s[1] / 100.0;					// a fraction handed to madVR / Chromecast / overlay
		return true;
	}
	if ( ! ( w.wireCode[0] == w.wireCode[1] && w.wireCode[1] == w.wireCode[2] ) )
		return false;							// unequal (or partly unknown) codes: no gray level
	return WireCodeToProp ( w.wireCode[1], w.wireBits, w.encodingRange, pProp );
}

double ReadingGrayProp ( const CColor & aReading, double slotLevel, bool bUseRoundDown, bool b10bit, bool is16_235 )
{
	double prop;
	if ( ReadingWireGrayProp ( aReading, & prop ) )
		return prop;
	return GrayLevelToGrayProp ( slotLevel, bUseRoundDown, b10bit, is16_235 );
}

// The grayscale's slot level: the stored nominal level snapped to the current
// grid when the document carries one per slot, else the even ramp.
// CMeasure::GetGrayPercent is this function.
double GrayScaleSlotLevel ( int index, int size, const double * nominalLevels, int nominalCount, bool bUseRoundDown, bool b10bit, bool is16_235 )
{
	if ( nominalLevels != NULL && nominalCount == size && index >= 0 && index < size )
		return GrayLevelToGrayProp ( nominalLevels[index], bUseRoundDown, b10bit, is16_235 ) * 100.0;
	return ArrayIndexToGrayLevel ( index, size, bUseRoundDown, b10bit, is16_235 );
}

// The slot each series' sweep drives on the current grid (Measure.cpp's
// near-black and near-white sweeps): near black at i% (2i% in PQ), near white
// at clip - size + i %. ArrayIndexToGrayLevel ( n, 101, ... ) is the same
// arithmetic as GrayLevelToGrayProp ( n, ... ) * 100, so this is also the X
// every chart computed by the second form.
double GraySeriesSlotLevel ( const GraySeriesView & v, int index )
{
	switch ( v.series )
	{
		case GRAY_SERIES_NEAR_BLACK:
			return ArrayIndexToGrayLevel ( index * ( v.pqNearBlack ? 2 : 1 ), 101, v.bUseRoundDown, v.b10bit, v.is16_235 );
		case GRAY_SERIES_NEAR_WHITE:
			return ArrayIndexToGrayLevel ( v.nearWhiteClipCol - v.size + index, 101, v.bUseRoundDown, v.b10bit, v.is16_235 );
		default:
			return GrayScaleSlotLevel ( index, v.size, v.nominalLevels, v.nominalCount, v.bUseRoundDown, v.b10bit, v.is16_235 );
	}
}

bool GraySeriesDriveProp ( const GraySeriesView & v, int index, double * pProp )
{
	if ( v.readings == NULL || index < 0 || index >= v.size )
		return false;
	return ReadingWireGrayProp ( v.readings[index], pProp );
}

double GraySeriesLevel ( const GraySeriesView & v, int index )
{
	double prop;
	if ( GraySeriesDriveProp ( v, index, & prop ) )
		return prop * 100.0;
	return GraySeriesSlotLevel ( v, index );
}

// The slot's proportion, quantized ONCE from the level the sweep asked for:
// floor(v) / grid under round-down, floor(v + 0.5) / grid otherwise, where v
// is the nominal level on the grid. Re-quantizing the slot PERCENTAGE instead
// (GrayLevelToGrayProp ( GraySeriesSlotLevel ( ... ) )) truncated twice under
// round-down: code / grid * 100 / 100 * grid lands a hair below the code at
// some levels and floor() drops a whole code (219 grid, 5%: 9/219 instead of
// the 10/219 the disc shows). Under round-to-nearest the second rounding
// returns the same code, so that value is unchanged bit for bit.
double GraySeriesSlotProp ( const GraySeriesView & v, int index )
{
	switch ( v.series )
	{
		case GRAY_SERIES_NEAR_BLACK:
			return GrayLevelToGrayProp ( (double) ( index * ( v.pqNearBlack ? 2 : 1 ) ), v.bUseRoundDown, v.b10bit, v.is16_235 );
		case GRAY_SERIES_NEAR_WHITE:
			return GrayLevelToGrayProp ( (double) ( v.nearWhiteClipCol - v.size + index ), v.bUseRoundDown, v.b10bit, v.is16_235 );
		default:
			if ( v.nominalLevels != NULL && v.nominalCount == v.size && index >= 0 && index < v.size )
				return GrayLevelToGrayProp ( v.nominalLevels[index], v.bUseRoundDown, v.b10bit, v.is16_235 );
			if ( v.size < 2 )
				return 0.0;						// as ArrayIndexToGrayLevel: no ramp
			{
				// The even ramp, ArrayIndexToGrayLevel's arithmetic without its * 100.
				const double grid = VideoCodeGrid ( v.b10bit, v.is16_235 );
				const double x = (double) index / (double) ( v.size - 1 ) * grid;
				return ( v.bUseRoundDown ? floor ( x ) : floor ( x + 0.5 ) ) / grid;
			}
	}
}

double GraySeriesProp ( const GraySeriesView & v, int index )
{
	double prop;
	if ( GraySeriesDriveProp ( v, index, & prop ) )
		return prop;
	return GraySeriesSlotProp ( v, index );
}


// Reference for black (0%) on the grayscale page, shared by the grid cells
// and the RGB levels pane, so they print one number, and by the dE chart,
// the CIE chart and the export (the charts and export weigh gray-world
// differently in PQ, as they do on every step).
// The w/gamma target there is the transfer function's own: the display's
// black for BT.1886, black compensation and HLG with a target black, light
// for tone-mapped PQ and the camera-gamma offsets, but exactly zero for a
// pure power law, L*, sRGB and PQ without tone mapping.
// A zero target has no finite luminance error, and with Y == 0 its XYZ is all
// zeros, so the white point's chromaticity is gone with it: rebuild it from
// the reference white at the measured luminance - the target "Absolute Y
// w/o gamma" uses - which leaves black's tint as the only error. The test is
// in cd/m2 (aReference's Y is relative to YWhite), so a target built from a
// floored on/off black counts as zero instead of blowing the ratio up.
// noDataColor when there is no target or no white to scale by.
CColor BlackTargetReference ( const CColor & aMeasure, double YWhite, const CColor & aReference, const CColor & refWhite )
{
	if ( !aReference.isValid() || !( YWhite > 0.0 ) )
		return noDataColor;
	if ( HasMeasuredLight ( aReference.GetY() * YWhite ) )
		return aReference;

	ColorxyY tmpColor ( refWhite.GetxyYValue() );
	tmpColor[2] = aMeasure.GetY() / YWhite;
	CColor blackRef;
	blackRef.SetxyYValue ( tmpColor );
	return blackRef;
}

// THE NEAR-CHART WHITE (near black's charts, near white's luma and lux
// traces). The point is in lux when it shows one: a lux trace, or a luma trace
// in luminance curve mode 1 whose reading carries a lux value. Then the white
// must carry lux and its lux is used. Otherwise the point is in cd/m2 and the
// white's Y is used, whatever its lux status. That includes the R, G and B
// traces: they divide their channel by the white's LUMA on purpose (HCFR's RGB
// matrix gives R = G = B = Y at the target white, so the trace shows each
// channel's gain against it). Main took GetLuxOrLumaValue for every trace, the
// white's lux in curve mode 1 - a point in cd/m2 divided by lux.
// A white is usable when it is valid and that value is finite and > 0. The
// gray scale's top when usable, else near white's top, else none (0).
static double NearChartWhiteOf ( const CColor & c, bool bLux )
{
	if ( ! c.isValid () || ( bLux && ! c.HasLuxValue () ) )
		return 0.0;
	const double y = bLux ? c.GetLuxValue () : c.GetY ();
	return ( y > 0.0 && _finite ( y ) ) ? y : 0.0;
}

double NearChartWhite ( int colorSpace, int luminanceCurveMode, bool pointHasLux, const CColor & grayTop, const CColor & nearWhiteTop, bool * pFromGrayTop )
{
	const bool bLux = ( colorSpace == 2 ) || ( colorSpace == 1 && luminanceCurveMode == 1 && pointHasLux );
	double y = NearChartWhiteOf ( grayTop, bLux );
	if ( pFromGrayTop )
		*pFromGrayTop = ( y > 0.0 );
	if ( y > 0.0 )
		return y;
	return NearChartWhiteOf ( nearWhiteTop, bLux );
}

// See Color.h: the gray scale's measured 100% reading, else the on/off white.
CColor GrayScaleWhite ( const CColor * readings, int size, const CColor & onOffWhite, bool ( * isPlaceholder ) ( const CColor & ) )
{
	if ( readings != NULL && size > 0 && readings[size-1].isValid () && ! ( isPlaceholder && isPlaceholder ( readings[size-1] ) ) )
	{
		const double y = readings[size-1].GetY ();
		if ( _finite ( y ) && y > 0.0 )
			return readings[size-1];
	}
	return onOffWhite;
}

// See Color.h: the gray scale's measured 0% reading, else the on/off black.
CColor GrayScaleBlack ( const CColor * readings, int size, const CColor & onOffBlack )
{
	if ( readings != NULL && size > 0 && readings[0].isValid () && _finite ( readings[0].GetY () ) )
		return readings[0];
	return onOffBlack;
}
